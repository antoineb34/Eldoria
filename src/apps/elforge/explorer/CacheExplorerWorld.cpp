#include <iostream>
#include "explorer/CacheExplorer.h"

#include <imgui.h>
#include <algorithm>
#include <stdexcept>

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
        source, worldSession_->session());
}

void CacheExplorer::refreshWorldDraft()
{
    if (!worldSession_) return;
    const auto& world = worldSession_->world();
    std::optional<eld::assets::region::RegionId> id;
    if (state_.activeMap && world.region(state_.activeMap->indexEntry.regionId)) {
        id = state_.activeMap->indexEntry.regionId;
    } else {
        for (const auto requested : worldSession_->session().target().regions) {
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
    state_.activeMap = view.build(entry, worldSession_->session().sourceRegion(*id), *world.region(*id));
    state_.mapViewError.clear();
    state_.selectedMapLocationOrdinal.reset();
    state_.mapViewportDirty = true;
}

void CacheExplorer::openSelectedWorldDraft()
{
    if (!state_.activeMap || worldSession_) return;

    const auto id = state_.activeMap->indexEntry.regionId;
    const auto origin = state_.activeMap->region.origin();

    worldSession_ =
        std::make_unique<eld::forge::WorldInspection>(
            assets_.cache(),
            forge::CommandSequence{
                forge::WorldTarget{{id}}, {}
            });

    worldEditArea_ = {origin.x + 32, origin.y + 32, 1, 1};
    worldForgeStatus_ = "Draft opened";
}


void CacheExplorer::updateWorldEditor()
{
    auto& editor = state_.worldEditor;



    try {
        if (editor.livePreviewVisible &&
            !editor.gesture.stroke() &&
            !editor.pendingStroke) {
            refreshWorldDraft();
            editor.livePreviewVisible = false;
            editor.previewDabCount = 0;
        }

        if (editor.pendingStroke) {
            editor.livePreviewVisible = false;
            editor.previewDabCount = 0;
            auto stroke = std::move(*editor.pendingStroke);
            editor.pendingStroke.reset();

            if (!worldSession_) {
                throw std::runtime_error("No active world draft");
            }

            if (stroke.generation != worldSession_->session().generation()) {
                throw std::runtime_error(
                    "World changed during terrain stroke");
            }

            forge::SculptTerrain command{
                stroke.sourcePlane,
                stroke.brush,
                std::move(stroke.dabs)
            };

            worldSession_->execute({
                worldSession_->session().target(),
                {forge::WorldCommand{std::move(command)}}
            });

            refreshWorldDraft();
            editor.status = "Terrain updated";
            std::cout << "[Terrain] Applied successfully" << std::endl;
        }

        if (std::exchange(editor.undoRequested, false)
            && worldSession_ && worldSession_->session().canUndo()) {
            worldSession_->undo();
            refreshWorldDraft();
            editor.status = "Undo";
        }

        if (std::exchange(editor.redoRequested, false)
            && worldSession_ && worldSession_->session().canRedo()) {
            worldSession_->redo();
            refreshWorldDraft();
            editor.status = "Redo";
        }

        const auto* stroke = editor.gesture.stroke()
            ? &*editor.gesture.stroke() : nullptr;

        if (stroke && worldSession_ && state_.activeMap &&
            editor.enabled &&
            stroke->generation == worldSession_->session().generation() &&
            !editor.undoRequested && !editor.redoRequested &&
            stroke->dabs.size() != editor.previewDabCount &&
            ImGui::GetTime() - editor.lastPreviewTime >= 0.10) {

            const auto started = ImGui::GetTime();
            editor.lastPreviewTime = started;
            editor.previewDabCount = stroke->dabs.size();

            const auto& world = worldSession_->world();

            auto candidate = worldSession_->session().previewTerrain(
                *stroke, world, {});

            for (const auto& finding : candidate.findings) {
                if (finding.kind == forge::TerrainFinding::Kind::Error) {
                    throw std::runtime_error(finding.message);
                }
            }

            for (const auto id : candidate.dependencies.nativeRegions) {
                const auto& targets = worldSession_->session().target().regions;

                if (std::find(targets.begin(), targets.end(), id)
                    == targets.end()) {
                    throw std::runtime_error(
                        "Brush crosses the active draft boundary");
                }
            }

            const auto entry = state_.activeMap->indexEntry;

            for (auto& region : candidate.regions) {
                if (region.id != entry.regionId) continue;

                const MapView view(
                    assets_.regions, assets_.floors,
                    assets_.locations, assets_.models,
                    modelLibrary_, textureLibrary_);

                auto preview = view.build(
                    entry,
                    worldSession_->session().sourceRegion(entry.regionId),
                    std::move(region));

                // Preserve the camera elevation during sculpting.
                preview.averagePlaneHeights =
                    state_.activeMap->averagePlaneHeights;

                state_.activeMap = std::move(preview);
                state_.mapViewportDirty = true;
                editor.livePreviewVisible = true;
                editor.status = "Sculpting...";

                std::cout << "[Terrain] Live preview: "
                          << stroke->dabs.size() << " dabs"
                          << std::endl;
                break;
            }
        }

    } catch (const std::exception& error) {
        editor.status = error.what();
        std::cout << "[Terrain] Error: "
                  << error.what() << std::endl;
        editor.gesture.cancel();

        editor.previewDabCount = 0;
        editor.livePreviewVisible = false;

        if (worldSession_) refreshWorldDraft();

    }

    editor.draftOpen = worldSession_ != nullptr;
    editor.generation = worldSession_
        ? worldSession_->session().generation() : 0;
}

void CacheExplorer::renderWorldEditorToolbar()
{
    if (!state_.activeMap) return;

    auto& editor = state_.worldEditor;
    editor.brush.constrainHeight = true;

    if (ImGui::Button(editor.enabled
            ? "Exit terrain editor" : "Edit terrain")) {
        editor.enabled = !editor.enabled;
        editor.gesture.cancel();

        if (editor.enabled) {
            try {
                openSelectedWorldDraft();
                refreshWorldDraft();
            } catch (const std::exception& error) {
                editor.status = error.what();
        std::cout << "[Terrain] Error: "
                  << error.what() << std::endl;
                editor.enabled = false;
            }
        }
    }

    if (!editor.enabled) return;

    ImGui::SameLine();

    const auto tool = [&](const char* name, WorldEditorTool value) {
        const bool active = editor.tool == value;

        if (active) {
            ImGui::PushStyleColor(
                ImGuiCol_Button,
                ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        }

        if (ImGui::Button(name)) {
            editor.tool = value;
            editor.gesture.cancel();
        }

        if (active) ImGui::PopStyleColor();

        ImGui::SameLine();
    };

    tool("Select", WorldEditorTool::Select);
    tool("Raise", WorldEditorTool::Raise);
    tool("Lower", WorldEditorTool::Lower);
    tool("Flatten", WorldEditorTool::Flatten);
    tool("Smooth", WorldEditorTool::Smooth);

    if (ImGui::Button("Undo")) editor.undoRequested = true;
    ImGui::SameLine();
    if (ImGui::Button("Redo")) editor.redoRequested = true;

    float radius = static_cast<float>(editor.brush.radius);
    float strength = static_cast<float>(editor.brush.strength);

    ImGui::SetNextItemWidth(140);
    if (ImGui::SliderFloat("Radius", &radius, 1.0f, 12.0f)) {
        editor.brush.radius = radius;
    }

    ImGui::SameLine();
    ImGui::SetNextItemWidth(140);

    if (ImGui::SliderFloat("Strength", &strength, 0.0625f, 1.0f)) {
        editor.brush.strength = strength;
    }

    ImGui::SameLine();
    ImGui::SetNextItemWidth(110);

    int falloff = static_cast<int>(editor.brush.falloff);

    constexpr const char* falloffOptions[]{
        "Constant", "Linear", "Smooth"
    };

    if (ImGui::Combo("Falloff", &falloff,
                     falloffOptions, 3)) {
        editor.brush.falloff =
            static_cast<forge::TerrainFalloff>(falloff);
    }

    if (editor.tool == WorldEditorTool::Flatten) {
        int height = editor.brush.flattenTicks.value_or(16);
        ImGui::SetNextItemWidth(140);
        ImGui::InputInt("Target height (ticks)", &height);
        editor.brush.flattenTicks = height;
    }

    if (!editor.status.empty()) {
        ImGui::TextWrapped("%s", editor.status.c_str());
    }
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
    const auto preview = [&] { refreshWorldDraft(); };
    const auto apply = [&](std::vector<Command> edits) {
        worldSession_->execute({
            worldSession_->session().target(), std::move(edits)});
        preview();
        worldForgeStatus_ = "Draft updated";
    };

    ImGui::BeginDisabled(!state_.activeMap || bool(worldSession_));
    if (ImGui::Button("Open selected region")) {
        perform([&] { openSelectedWorldDraft(); });
    }
    ImGui::EndDisabled();

    ImGui::InputText("Recipe path", worldRecipePath_.data(), worldRecipePath_.size());
    if (ImGui::Button("Replay recipe")) perform([&] {
        const auto recipe = CommandReader{}.load(worldRecipePath_.data());
        if (worldSession_) {
            worldSession_->execute(recipe);
        } else {
            worldSession_ = std::make_unique<WorldInspection>(
                assets_.cache(), recipe);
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
                const auto placement = worldSession_->session().placementAt(id, *state_.selectedMapLocationOrdinal);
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
        if (ImGui::Button("Undo")) perform([&] { worldSession_->undo(); preview(); });
        ImGui::SameLine();
        if (ImGui::Button("Redo")) perform([&] { worldSession_->redo(); preview(); });
        ImGui::SameLine();
        if (ImGui::Button("Preview")) perform(preview);
        ImGui::SameLine();
        if (ImGui::Button("Validate")) perform([&] {
            const auto validation = worldSession_->session().validate();
            worldForgeStatus_ = validation.valid() ? "Draft is representable" : validation.errors.front().message;
        });
        ImGui::SameLine();
        if (ImGui::Button("Discard draft")) perform([&] {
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
