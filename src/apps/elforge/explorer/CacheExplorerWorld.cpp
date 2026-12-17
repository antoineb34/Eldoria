#include "explorer/CacheExplorer.h"

#include <imgui.h>

#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "views/map/MapView.h"

namespace eld::elforge {

std::optional<eld::world::TilePosition>
CacheExplorer::selectedWorldTile() const
{
    if (!state_.activeMap || !state_.selectedMapTile) {
        return std::nullopt;
    }

    const auto& tile = *state_.selectedMapTile;
    const auto origin = state_.activeMap->region.origin();

    if (tile.plane >= eld::world::Region::PlaneCount ||
        !eld::world::Terrain::contains({tile.x, tile.y})) {
        return std::nullopt;
    }

    return eld::world::TilePosition{
        origin.x + tile.x,
        origin.y + tile.y,
        static_cast<int>(tile.plane)
    };
}

std::unique_ptr<eld::forge::PlaytestSnapshot>
CacheExplorer::createPlaytestSnapshot(
    const std::filesystem::path& source) const
{
    if (!worldSession_) return nullptr;

    return std::make_unique<eld::forge::PlaytestSnapshot>(
        source, *worldSession_);
}

void CacheExplorer::renderWorldForge()
{
    using namespace eld::forge;
    if (!worldForgeOpen_) return;
    ImGui::SetNextWindowSize({650, 580}, ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("World Forge", &worldForgeOpen_)) {
        ImGui::End();
        return;
    }
    const auto perform = [&](auto&& operation) {
        try {
            operation();
        } catch (const std::exception& error) {
            worldForgeStatus_ = error.what();
        }
    };
    const auto preview = [&] {
        const auto world = worldSession_->preview();
        std::optional<eld::assets::region::RegionId> id;
        if (state_.activeMap && world.region(state_.activeMap->indexEntry.regionId)) {
            id = state_.activeMap->indexEntry.regionId;
        } else {
            for (const auto requested : worldSession_->target().regions) {
                if (world.region(requested)) {
                    id = requested;
                    break;
                }
            }
        }
        if (!id) return;
        const auto index = assets_.regions.index();
        const auto* association = index.find(*id);
        const auto entry = association ? *association : eld::assets::metadata::RegionIndexEntry{*id};
        if (!state_.activeMap || state_.activeMap->indexEntry.regionId != *id) {
            state_.selection = {.type = CacheTreeNodeType::MapRegion, .label = "Region " + std::to_string(*id),
                                .regionId = *id, .indexId = 4};
            handleSelectionChanged();
            const auto origin = world.region(*id)->origin();
            worldEditArea_ = {origin.x + 32, origin.y + 32, 1, 1};
        }
        const MapView view(assets_.regions, assets_.floors, assets_.locations, assets_.models, modelLibrary_, textureLibrary_);
        state_.activeMap = view.build(entry, worldSession_->sourceRegion(*id), *world.region(*id));
        state_.mapViewError.clear();
        state_.selectedMapLocationOrdinal.reset();
        state_.mapViewportDirty = true;
    };
    const auto apply = [&](std::vector<Command> edits) {
        CommandExecutor{}.execute(*worldSession_, {worldSession_->target(), std::move(edits)}, &assets_.floors);
        preview();
        worldForgeStatus_ = "Draft updated";
    };

    ImGui::BeginDisabled(!state_.activeMap || bool(worldSession_));
    if (ImGui::Button("Open selected region")) perform([&] {
        const auto id = state_.activeMap->indexEntry.regionId;
        const auto origin = state_.activeMap->region.origin();
        auto session = std::make_unique<WorldSession>(assets_.cache(), assets_.regions, assets_.locations);
        session->open({{id}});
        worldSession_ = std::move(session);
        worldEditArea_ = {origin.x + 32, origin.y + 32, 1, 1};
        worldForgeStatus_ = "Draft opened";
    });
    ImGui::EndDisabled();

    ImGui::InputText("Recipe path", worldRecipePath_.data(), worldRecipePath_.size());
    if (ImGui::Button("Replay recipe")) perform([&] {
        const auto recipe = CommandReader{}.load(worldRecipePath_.data());
        if (worldSession_) {
            CommandExecutor{}.execute(*worldSession_, recipe, &assets_.floors);
        } else {
            auto session = std::make_unique<WorldSession>(assets_.cache(), assets_.regions, assets_.locations);
            CommandExecutor{}.execute(*session, recipe, &assets_.floors);
            worldSession_ = std::move(session);
        }
        preview();
        worldForgeStatus_ = "Recipe applied to draft";
    });

    if (worldSession_) {
        if (state_.selectedMapTile && state_.activeMap && ImGui::Button("Use picked tile")) {
            const auto origin = state_.activeMap->region.origin();
            const auto point = *state_.selectedMapTile;
            worldEditArea_[0] = origin.x + point.x;
            worldEditArea_[1] = origin.y + point.y;
        }
        int sourcePlane = static_cast<int>(state_.mapPlane);
        if (ImGui::SliderInt("Source plane", &sourcePlane, 0, 3)) {
            state_.mapPlane = sourcePlane;
            state_.mapViewportDirty = true;
        }
        ImGui::InputInt4("World x, y, width, height", worldEditArea_.data());
        const WorldArea area{worldEditArea_[0], worldEditArea_[1], worldEditArea_[2], worldEditArea_[3], sourcePlane};
        constexpr const char* terrainOps[]{"Raise", "Lower", "Flatten", "Smooth", "Paint underlay", "Paint overlay",
                                           "Clear surface", "Set shape", "Rotate surface", "Set flags"};
        ImGui::Combo("Terrain operation", &worldEditOperation_, terrainOps, std::size(terrainOps));
        ImGui::InputInt(worldEditOperation_ < 4 ? "Elevation ticks or blend percent" : "Definition ID or native value",
                        &worldEditValue_);
        if (ImGui::Button("Apply terrain operation")) perform([&] {
            if (worldEditOperation_ < 4) {
                EditElevation edit{static_cast<TerrainBrushOperation>(worldEditOperation_), area};
                edit.strength = worldEditOperation_ < 2 ? worldEditValue_ / 16.0 :
                    worldEditOperation_ == 2 ? 1.0 : worldEditValue_ / 100.0;
                if (worldEditOperation_ == 2) edit.heightTicks = worldEditValue_;
                apply({WorldCommand{edit}});
            } else {
                apply({WorldCommand{EditSurface{static_cast<SurfaceOperation>(worldEditOperation_ - 4), area,
                                                worldEditValue_}}});
            }
        });
        ImGui::InputInt("Location definition", &worldEditDefinition_);
        ImGui::SliderInt("Quarter turns", &worldEditTurn_, 0, 3);
        const world::TerrainLayerPosition anchor{area.x, area.y, area.plane};
        if (ImGui::Button("Place location")) perform([&] {
            if (worldEditDefinition_ < 0 || worldEditDefinition_ > 65535) {
                throw ForgeError(ErrorKind::Operation, "Invalid location definition ID");
            }
            apply({WorldCommand{PlaceLocation{static_cast<std::uint16_t>(worldEditDefinition_), anchor, 10,
                                               static_cast<std::uint8_t>(worldEditTurn_)}}});
        });
        if (ImGui::Button("Select area locations")) perform([&] {
            apply({WorldCommand{SelectWorld{WorldSelectionKind::Locations, "viewport", area}}});
        });
        if (state_.activeMap && state_.selectedMapLocationOrdinal && ImGui::Button("Select picked location")) {
            perform([&] {
                const auto id = state_.activeMap->indexEntry.regionId;
                const auto placement = worldSession_->placementAt(id, *state_.selectedMapLocationOrdinal);
                if (!placement) throw ForgeError(ErrorKind::Selection, "Picked location is unavailable in this draft");
                SelectWorld select{WorldSelectionKind::Locations, "viewport"};
                select.placementIds.push_back(static_cast<std::uint64_t>(placement->id));
                apply({WorldCommand{std::move(select)}});
            });
        }
        ImGui::InputInt2("Move by x, y", worldTranslation_.data());
        const auto editLocations = [&](PlacementOperation operation) {
            if (area.x < 0 || area.x > 16383 || area.y < 0 || area.y > 16383 ||
                worldTranslation_[0] < -16383 || worldTranslation_[0] > 16383 ||
                worldTranslation_[1] < -16383 || worldTranslation_[1] > 16383) {
                throw ForgeError(ErrorKind::Operation, "Location pivot or offset is outside the world");
            }
            const world::TerrainLayerPosition target{area.x + worldTranslation_[0],
                                                    area.y + worldTranslation_[1], area.plane};
            apply({WorldCommand{EditPlacements{operation, "viewport", anchor, target, worldEditTurn_, "Viewport group"}}});
        };
        if (ImGui::Button("Move / rotate")) perform([&] { editLocations(PlacementOperation::Move); });
        ImGui::SameLine();
        if (ImGui::Button("Duplicate")) perform([&] { editLocations(PlacementOperation::Duplicate); });
        ImGui::SameLine();
        if (ImGui::Button("Group")) perform([&] { editLocations(PlacementOperation::Group); });
        ImGui::SameLine();
        if (ImGui::Button("Ungroup")) perform([&] { editLocations(PlacementOperation::Ungroup); });
        if (ImGui::Button("Undo")) perform([&] { worldSession_->undo(worldSession_->preview(), {}, {}); preview(); });
        ImGui::SameLine();
        if (ImGui::Button("Redo")) perform([&] { worldSession_->redo(worldSession_->preview(), {}, {}); preview(); });
        ImGui::SameLine();
        if (ImGui::Button("Preview")) perform(preview);
        ImGui::SameLine();
        if (ImGui::Button("Validate")) perform([&] {
            const auto validation = worldSession_->validate();
            worldForgeStatus_ = validation.valid() ? "Draft is representable" : validation.errors.front().message;
        });
        ImGui::SameLine();
        if (ImGui::Button("Discard draft")) perform([&] {
            worldSession_->revert();
            worldSession_.reset();
            handleSelectionChanged();
            worldForgeStatus_ = "Draft discarded";
        });
        ImGui::Checkbox("This cache is an isolated authoring copy", &isolatedWorldCopy_);
        ImGui::BeginDisabled(!isolatedWorldCopy_);
        if (ImGui::Button("Publish region batch")) perform([&] {
            const auto changed = worldSession_->commit(assets_.regions);
            state_.rootNode = treeBuilder_.build(assets_);
            preview();
            worldForgeStatus_ = "Published " + std::to_string(changed.size()) + " regions";
        });
        ImGui::EndDisabled();
    }
    if (!worldForgeStatus_.empty()) ImGui::TextWrapped("%s", worldForgeStatus_.c_str());
    ImGui::End();
}

}
