#include <iostream>
#include <filesystem>
#include "explorer/CacheExplorer.h"

#include <imgui.h>
#include <algorithm>
#include <stdexcept>

#include "command/CommandExecutor.h"
#include "live/LiveWorkspace.h"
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
    const std::filesystem::path& source)
{
    using namespace eld::forge;

    if (authoringHost_) {
        bool changes = false;

        if (!authoringHost_->tryAccess([&](auto& workspace) {
            const auto status = workspace.status();

            for (const auto& [name, draft] :
                    status.at("drafts").items()) {

                if (draft.value("delivered", false) ||
                    draft.value("history_cursor",
                                std::size_t{0}) > 0) {
                    changes = true;
                    break;
                }
            }
        })) {
            throw std::runtime_error(
                "Forge busy; retry project playtest");
        }

        for (const auto& [key, session] :
                studioDefinitionDrafts_) {
            if (session && !sharedDefinitions_.contains(key))
                changes = true;
        }

        if (!changes)
            return nullptr;

        return std::make_unique<PlaytestSnapshot>(
            source,
            PlaytestSnapshot::Publisher{
                [this](const auto& destination) {
                    publishStudioAssetDrafts(destination,true);
                }
            });
    }

    if (!worldSession_)
        return nullptr;

    return std::make_unique<PlaytestSnapshot>(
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


void CacheExplorer::renderStudioProjectMenu() {
    ImGui::SameLine();

    if (ImGui::Button("Project"))
        ImGui::OpenPopup("StudioProject");

    if (ImGui::BeginPopup("StudioProject")) {
        ImGui::TextUnformatted("ELDORIA PROJECT");
        ImGui::Separator();

        if (authoringHost_) {
            ImGui::TextDisabled(
                "Live recovery journal; asset tabs save explicitly");

            ImGui::Text("Revision %llu",
                static_cast<unsigned long long>(
                    sharedRevision_));
        } else {
            ImGui::TextDisabled("Local draft");
        }


        if (ImGui::MenuItem("Save current asset", "Ctrl+S")) {
            try {
                saveCurrentDocument();
                worldForgeStatus_ = studioDefinitionStatus_;
            } catch (const std::exception& error) {
                worldForgeStatus_ = error.what();
            }
        }

        if (ImGui::Button("Restore checkpoint...")) ImGui::OpenPopup("RestoreProjectCheckpoint");
        if (ImGui::BeginPopup("RestoreProjectCheckpoint")) {
            ImGui::InputText("Directory",studioRestorePath_.data(),studioRestorePath_.size());
            if (ImGui::Button("Restore")) {
                try {
                    restoreStudioAssetDrafts(studioRestorePath_.data());
                    worldForgeStatus_=studioDefinitionStatus_;
                    ImGui::CloseCurrentPopup();
                } catch (const std::exception& error) { worldForgeStatus_=error.what(); }
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }

        if (ImGui::MenuItem("Playtest project", "F5"))
            studioPlayRequested_ = true;

        ImGui::BeginDisabled(!hasWorldDraft());

        if (ImGui::MenuItem("Validate world")) {
            try {
                if (authoringHost_) {
                    if (!authoringHost_->tryAccess(
                        [&](auto& workspace) {
                            const auto revision =
                                workspace.worldRevision();

                            if (!revision)
                                return;

                            const auto validation =
                                workspace.worldInspection(
                                    revision->name)
                                .session().validate();

                            worldForgeStatus_ =
                                validation.valid()
                                ? "World validation passed"
                                : validation.errors.front().message;
                        })) {
                        worldForgeStatus_ =
                            "Forge busy; retry validation";
                    }
                } else if (worldSession_) {
                    const auto validation =
                        worldSession_->session().validate();

                    worldForgeStatus_ =
                        validation.valid()
                        ? "World validation passed"
                        : validation.errors.front().message;
                }
            } catch (const std::exception& error) {
                worldForgeStatus_ = error.what();
            }
        }

        ImGui::EndDisabled();

        ImGui::Separator();

        if (ImGui::MenuItem("Save workspace layout")) {
            saveStudioSettings();
            worldForgeStatus_ = "Workspace layout saved";
        }

        if (ImGui::MenuItem("Reset workspace layout")) {
            navigationRatio_ = 0.17f;
            inspectorRatio_ = 0.21f;
            libraryRatio_ = 0.32f;
            studio_.inspector = true;
            studio_.assetLibrary = true;
            saveStudioSettings();
        }

        if (!worldForgeStatus_.empty()) ImGui::TextWrapped("%s",worldForgeStatus_.c_str());
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!authoringHost_);
    static bool omitUncommittedModels=false;
    if (ImGui::Button("Publish cache…")) {
        omitUncommittedModels=false;
        ImGui::OpenPopup("PublishUnifiedProject");
    }
    ImGui::EndDisabled();
    if (ImGui::BeginPopup("PublishUnifiedProject")) {
        ImGui::TextWrapped("Export committed assets, definition edits and world changes into a new cache. Commit edited model drafts first.");
        ImGui::TextDisabled("The original cache remains unchanged.");
        ImGui::InputText("Destination",studioPublishPath_.data(),studioPublishPath_.size());
        ImGui::Checkbox("Leave uncommitted models as drafts",&omitUncommittedModels);
        if (ImGui::Button("Publish")) {
            try {
                publishStudioAssetDrafts(studioPublishPath_.data(),omitUncommittedModels);
                worldForgeStatus_=studioDefinitionStatus_;
                ImGui::CloseCurrentPopup();
            } catch (const std::exception& error) { worldForgeStatus_=error.what(); }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        if (!worldForgeStatus_.empty()) ImGui::TextWrapped("%s",worldForgeStatus_.c_str());
        ImGui::EndPopup();
    }

}

void CacheExplorer::openSharedWorld()
{
    if (!state_.activeMap || !authoringHost_) return;

    const auto id = state_.activeMap->indexEntry.regionId;

    if (!authoringHost_->tryAccess([&](auto& workspace) {
        sharedSession_ = workspace.localEditorSession();

        if (!workspace.worldRevision()) {
            const auto result = workspace.run({
                {"op", "open"},
                {"session", sharedSession_},
                {"id", "editor-open-world"},
                {"draft", "world"},
                {"shared", true},
                {"target", {
                    {"type", "world"},
                    {"regions", nlohmann::json::array({id})}
                }}
            });

            if (!result.value("ok", false))
                throw std::runtime_error(
                    result.value("message", "Cannot open shared draft"));
        }

        auto revision = workspace.worldRevision();

        const auto& targets =
            workspace.worldInspection(revision->name)
                .session().target().regions;

        if (std::find(targets.begin(), targets.end(), id)
            == targets.end()) {
            const auto result = workspace.run({
                {"op", "expand_world"},
                {"session", sharedSession_},
                {"draft", revision->name},
                {"revision", revision->revision},
                {"regions", nlohmann::json::array({id})},
                {"id", "editor-expand-" +
                    std::to_string(revision->revision)}
            });

            if (!result.value("ok", false))
                throw std::runtime_error(
                    result.value("message", "Expansion rejected"));

            revision = workspace.worldRevision();
        }

        sharedRenderedRegion_.reset();
        sharedDraft_ = revision->name;
        sharedRevision_ = revision->revision;
        sharedPreviewRevision_ = revision->previewRevision;
        sharedDraftOpen_ = true;
    })) {
        throw std::runtime_error("Forge is busy; try again");
    }

    worldForgeStatus_ = "Shared world draft opened";
}

void CacheExplorer::updateSharedWorld()
{
    auto& editor = state_.worldEditor;

    try {
        authoringHost_->tryAccess([&](auto& workspace) {
            const auto revision = workspace.worldRevision();

            sharedDraftOpen_ = revision.has_value();
            editor.draftOpen = false;

            if (!revision || !state_.activeMap) {
                sharedRenderedRegion_.reset();
                editor.gesture.cancel();
                editor.pendingStroke.reset();
                editor.livePreviewVisible = false;
                editor.previewDabCount = 0;
                return;
            }

            if (sharedSession_.empty())
                sharedSession_ = workspace.localEditorSession();

            const auto& inspection =
                workspace.worldInspection(revision->name);

            const auto& session = inspection.session();
            const auto& world = inspection.world();
            const auto entry = state_.activeMap->indexEntry;
            const auto id = entry.regionId;
            const auto* region = world.region(id);

            const auto& targets = session.target().regions;
            const bool editable =
                std::find(targets.begin(), targets.end(), id)
                    != targets.end();

            if (!region || !editable) {
                sharedRenderedRegion_.reset();
                editor.livePreviewVisible = false;
                editor.previewDabCount = 0;
                editor.gesture.cancel();
                editor.pendingStroke.reset();
                editor.status = "Select a region in the shared draft";
                return;
            }

            const auto rebuild = [&](const auto& geometry) {
                const MapView view(
                    assets_.regions, assets_.floors,
                    assets_.locations, assets_.models,
                    modelLibrary_, textureLibrary_);

                auto next = view.build(
                    entry, session.sourceRegion(id), geometry);

                next.averagePlaneHeights =
                    state_.activeMap->averagePlaneHeights;

                next.cameraOffset =
                    state_.activeMap->cameraOffset;

                state_.activeMap = std::move(next);
                state_.mapViewportDirty = true;
            };

            const bool stale =
                sharedRenderedRegion_ != id ||
                sharedDraft_ != revision->name ||
                sharedRevision_ != revision->revision ||
                sharedPreviewRevision_ != revision->previewRevision;

            if (stale) {
                state_.paintStroke.reset();
                state_.objectDrag.reset();
                studio_.selection.clear();
                state_.worldClick.reset();
                editor.gesture.cancel();
                editor.pendingStroke.reset();
                editor.livePreviewVisible = false;
                editor.previewDabCount = 0;
                state_.selectedMapLocationOrdinal.reset();
                rebuild(*region);
                sharedRenderedRegion_ = id;
            }

            sharedDraft_ = revision->name;
            sharedRevision_ = revision->revision;
            sharedPreviewRevision_ = revision->previewRevision;

            editor.draftOpen = revision->shared;
            editor.generation = sharedRevision_;

            if (!revision->shared) {
                editor.status = "World draft is not shared";
                return;
            }

            const bool undo =
                std::exchange(editor.undoRequested, false);
            const bool redo =
                std::exchange(editor.redoRequested, false);

            if (undo || redo) {
                editor.gesture.cancel();
                editor.pendingStroke.reset();
                editor.livePreviewVisible = false;
                editor.previewDabCount = 0;

                const std::string operation =
                    undo ? "undo" : "redo";

                const auto result = workspace.run({
                    {"op", operation},
                    {"session", sharedSession_},
                    {"draft", sharedDraft_},
                    {"revision", sharedRevision_},
                    {"id", "editor-" + operation + "-" +
                        std::to_string(sharedRevision_)}
                });

                if (!result.value("ok", false))
                    throw std::runtime_error(
                        result.value("message",
                                     "History operation rejected"));

                // Undo/redo replaces the WorldInspection.
                // Do not use references to the previous session.
                sharedRenderedRegion_.reset();
                editor.draftOpen = false;
                editor.status = undo
                    ? "Shared undo applied"
                    : "Shared redo applied";
                return;
            }

            if (state_.worldClick) {
                using namespace eld::forge;
                using eld::studio::Tool;

                const auto click = *state_.worldClick;
                state_.worldClick.reset();

                if (click.region != id ||
                    click.generation != sharedRevision_) {
                    studio_.selection.clear();
                    editor.status = "World changed; selection cleared";
                    return;
                }

                std::vector<WorldCommand> commands;

                if (click.object) {
                    const auto placement =
                        session.placementAt(id, *click.object);

                    if (placement) {
                        studio_.select({
                            id,
                            static_cast<std::uint64_t>(placement->id)
                        });

                        if (click.tool == Tool::Erase ||
                            click.tool == Tool::Rotate ||
                            (click.tool == Tool::Move && click.tile)) {

                            const auto& locations =
                                state_.activeMap->region.locations();

                            const auto location = std::find_if(
                                locations.begin(), locations.end(),
                                [&](const auto& item) {
                                    return item.ordinal == *click.object;
                                });

                            if (location == locations.end()) {
                                editor.status = "Object no longer available";
                                return;
                            }

                            const int pivotX =
                                static_cast<int>((*location).tile.x);
                            const int pivotY =
                                static_cast<int>((*location).tile.y);
                            const int pivotPlane =
                                static_cast<int>((*location).tile.plane);

                            SelectWorld selection{
                                WorldSelectionKind::Locations,
                                "studio-selection"
                            };

                            selection.placementIds.push_back(
                                static_cast<std::uint64_t>(
                                    placement->id));

                            commands.emplace_back(
                                std::move(selection));

                            const auto operation =
                                click.tool == Tool::Erase
                                ? PlacementOperation::Remove
                                : click.duplicate
                                  ? PlacementOperation::Duplicate
                                : click.tool == Tool::Move
                                  ? PlacementOperation::Move
                                  : PlacementOperation::Rotate;

                            int destinationX = pivotX;
                            int destinationY = pivotY;

                            if (click.tool == Tool::Move && click.tile) {
                                const auto origin =
                                    state_.activeMap->region.origin();

                                destinationX = int(origin.x) + click.tile->x;
                                destinationY = int(origin.y) + click.tile->y;

                                if (destinationX == pivotX &&
                                    destinationY == pivotY)
                                    return;
                            }

                            commands.emplace_back(EditPlacements{
                                operation,
                                "studio-selection",
                                {pivotX, pivotY, pivotPlane},
                                {destinationX, destinationY, pivotPlane},
                                click.tool == Tool::Rotate ? 1 : 0,
                                "Studio selection"
                            });
                        }
                    }
                } else {
                    studio_.selection.clear();
                }

                if (!click.paintedTiles.empty()) {
                    const auto origin =
                        state_.activeMap->region.origin();

                    auto tiles = click.paintedTiles;

                    std::sort(tiles.begin(), tiles.end(),
                        [](const auto& a, const auto& b) {
                            if (a.plane != b.plane)
                                return a.plane < b.plane;
                            if (a.y != b.y)
                                return a.y < b.y;
                            return a.x < b.x;
                        });

                    for (std::size_t i = 0; i < tiles.size();) {
                        const auto first = tiles[i++];
                        int width = 1;

                        while (i < tiles.size() &&
                               tiles[i].plane == first.plane &&
                               tiles[i].y == first.y &&
                               tiles[i].x == first.x + width) {
                            ++width;
                            ++i;
                        }

                        commands.emplace_back(EditSurface{
                            SurfaceOperation::PaintUnderlay,
                            WorldArea{
                                int(origin.x) + first.x,
                                int(origin.y) + first.y,
                                width, 1, int(first.plane)
                            },
                            click.material
                        });
                    }
                }

                if (click.tile) {
                    const auto origin =
                        state_.activeMap->region.origin();

                    const int x =
                        static_cast<int>(origin.x) + click.tile->x;
                    const int y =
                        static_cast<int>(origin.y) + click.tile->y;
                    const int plane =
                        static_cast<int>(click.tile->plane);

                    const auto asset = click.asset
                        ? click.asset : studio_.placementAsset;

                    if (click.tool == Tool::Place && asset) {

                        commands.emplace_back(PlaceLocation{
                            *asset,
                            {x, y, plane},
                            10,
                            static_cast<std::uint8_t>(click.rotation)
                        });

                    } else if (click.tool == Tool::Paint) {

                        commands.emplace_back(EditSurface{
                            SurfaceOperation::PaintUnderlay,
                            WorldArea{x, y, 1, 1, plane},
                            worldEditValue_
                        });
                    }
                }

                if (!commands.empty()) {
                    std::vector<Command> batch;
                    batch.reserve(commands.size());

                    for (auto& command : commands)
                        batch.emplace_back(std::move(command));

                    const CommandSequence sequence{
                        session.target(),
                        std::move(batch)
                    };

                    const auto result = workspace.applyWorld(
                        sharedSession_,
                        sharedDraft_,
                        sharedRevision_,
                        "studio-click-" +
                            std::to_string(sharedRevision_),
                        sequence);

                    if (!result.value("ok", false))
                        throw std::runtime_error(
                            result.value("message",
                                         "World edit rejected"));

                    studio_.selection.clear();
                    sharedRenderedRegion_.reset();
                    editor.status = "World edit applied";
                    return;
                }
            }

            if (editor.pendingStroke) {
                auto stroke = std::move(*editor.pendingStroke);
                editor.pendingStroke.reset();
                editor.livePreviewVisible = false;
                editor.previewDabCount = 0;

                if (stroke.generation != sharedRevision_)
                    throw std::runtime_error(
                        "World changed during terrain stroke");

                forge::CommandSequence sequence{
                    session.target(),
                    {forge::WorldCommand{forge::SculptTerrain{
                        stroke.sourcePlane,
                        stroke.brush,
                        std::move(stroke.dabs)
                    }}}
                };

                const auto result = workspace.applyWorld(
                    sharedSession_, sharedDraft_, sharedRevision_,
                    "editor-stroke-" +
                        std::to_string(sharedRevision_),
                    sequence);

                if (!result.value("ok", false))
                    throw std::runtime_error(
                        result.value("message", "Stroke rejected"));

                const auto current = workspace.worldRevision();

                sharedRevision_ = current->revision;
                sharedPreviewRevision_ = current->previewRevision;
                editor.generation = sharedRevision_;

                const auto& updated =
                    workspace.worldInspection(sharedDraft_);

                if (const auto* next = updated.world().region(id))
                    rebuild(*next);

                editor.status = "Shared terrain updated; revision " +
                    std::to_string(sharedRevision_);
                return;
            }

            const auto& stroke = editor.gesture.stroke();

            if (!stroke && editor.livePreviewVisible) {
                rebuild(*region);
                editor.livePreviewVisible = false;
                editor.previewDabCount = 0;
            }

            if (stroke &&
                stroke->generation == sharedRevision_ &&
                stroke->dabs.size() != editor.previewDabCount &&
                ImGui::GetTime() - editor.lastPreviewTime >= 0.10) {

                editor.lastPreviewTime = ImGui::GetTime();

                auto previewStroke = *stroke;
                previewStroke.generation = session.generation();

                auto candidate = session.previewTerrain(
                    previewStroke, world, {});

                for (const auto& finding : candidate.findings) {
                    if (finding.kind ==
                        forge::TerrainFinding::Kind::Error)
                        throw std::runtime_error(finding.message);
                }

                for (const auto dependency :
                     candidate.dependencies.nativeRegions) {
                    if (std::find(targets.begin(), targets.end(),
                                  dependency) == targets.end())
                        throw std::runtime_error(
                            "Brush crosses the shared draft boundary");
                }

                for (const auto& geometry : candidate.regions) {
                    if (geometry.id != id) continue;

                    rebuild(geometry);
                    editor.livePreviewVisible = true;
                    break;
                }

                editor.previewDabCount = stroke->dabs.size();
                editor.status = "Sculpting shared terrain...";
            }
        });
    } catch (const std::exception& error) {
        editor.status = error.what();
        editor.gesture.cancel();
        editor.pendingStroke.reset();
        editor.previewDabCount = 0;
        editor.livePreviewVisible = false;
        sharedRenderedRegion_.reset();
    }
}

void CacheExplorer::openSelectedWorldDraft()
{
    if (authoringHost_) {
        openSharedWorld();
        return;
    }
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
    if (authoringHost_) {
        updateSharedWorld();
        return;
    }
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

    if (authoringHost_) {
        if (!ImGui::Begin("World Forge", &worldForgeOpen_)) {
            ImGui::End();
            return;
        }

        authoringHost_->tryAccess([&](auto& workspace) {
            const auto revision = workspace.worldRevision();
            if (!revision) return;

            const auto status = workspace.status();
            const auto& draft =
                status.at("drafts").at(revision->name);

            const auto policy =
                draft.value("history_policy", "personal");

            const char* policies[] = {
                "Personal history",
                "Collaborative history",
                "Owner only"
            };

            int selected = policy == "personal" ? 0 :
                           policy == "collaborative" ? 1 : 2;

            ImGui::SeparatorText("Collaboration");
            bool enabled = draft.value("reservations_enabled", false);
            if (ImGui::Checkbox("Enforce reservations", &enabled)) {
                const auto result = workspace.run({
                    {"op","reservations"},{"session",workspace.localEditorSession()},
                    {"draft",revision->name},{"revision",revision->revision},
                    {"id","editor-reservations-" + std::to_string(revision->revision)},
                    {"enabled",enabled}});
                worldForgeStatus_ = result.value("message", "Reservations updated");
                return;
            }
            const auto& reservations = draft.at("reservations");
            for (const auto& [region, assignee] : reservations.items()) {
                const auto name = assignee.template get<std::string>();
                ImGui::Text("Region %s: %s", region.c_str(), name.c_str());
            }
            if (state_.activeMap) {
                const auto id = state_.activeMap->indexEntry.regionId;
                if (ImGui::Button("Reserve selected region for me")) {
                    const auto result = workspace.run({
                        {"op","reserve_region"},{"session",workspace.localEditorSession()},
                        {"draft",revision->name},{"revision",revision->revision},
                        {"id","editor-reserve-" + std::to_string(revision->revision)},
                        {"region",id},{"assignee",draft.at("owner")}});
                    worldForgeStatus_ = result.value("message", "Region reserved");
                    return;
                }
                if (ImGui::Button("Release selected reservation")) {
                    const auto result = workspace.run({
                        {"op","reserve_region"},{"session",workspace.localEditorSession()},
                        {"draft",revision->name},{"revision",revision->revision},
                        {"id","editor-release-" + std::to_string(revision->revision)},
                        {"region",id},{"assignee",nullptr}});
                    worldForgeStatus_ = result.value("message", "Reservation released");
                    return;
                }
            }

            if (ImGui::Combo("History permissions",
                             &selected, policies, 3)) {
                const char* values[] = {
                    "personal", "collaborative", "owner_only"
                };

                const auto result = workspace.run({
                    {"op", "history_policy"},
                    {"session", workspace.localEditorSession()},
                    {"draft", revision->name},
                    {"revision", revision->revision},
                    {"policy", values[selected]},
                    {"id", "editor-policy-" +
                        std::to_string(revision->revision)}
                });

                if (!result.value("ok", false)) {
                    ImGui::OpenPopup("History policy rejected");
                }
            }

            if (ImGui::BeginPopupModal(
                    "History policy rejected", nullptr,
                    ImGuiWindowFlags_AlwaysAutoResize)) {
                ImGui::TextUnformatted(
                    "Forge rejected the permission change.");
                if (ImGui::Button("Close"))
                    ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
            }

            const auto cursor =
                draft.value("history_cursor", std::size_t{0});

            const auto& authors =
                draft.at("transaction_authors");


            ImGui::SeparatorText("World construction");

            if (state_.activeMap) {
                if (const auto tile = selectedWorldTile()) {
                    ImGui::Text("Selected tile: %d, %d, plane %d",
                        tile->x, tile->y, tile->plane);

                    if (ImGui::Button("Use selected tile")) {
                        worldEditArea_[0] = tile->x;
                        worldEditArea_[1] = tile->y;
                    }
                }

                ImGui::InputInt4(
                    "X, Y, width, height",
                    worldEditArea_.data());

                const int plane =
                    static_cast<int>(state_.mapPlane);

                const WorldArea area{
                    worldEditArea_[0],
                    worldEditArea_[1],
                    worldEditArea_[2],
                    worldEditArea_[3],
                    plane
                };

                const auto applyBatch = [&](std::vector<Command> commands) {
                    const auto current = workspace.worldRevision();

                    const CommandSequence sequence{
                        workspace.worldInspection(current->name)
                            .session().target(),
                        std::move(commands)
                    };

                    const auto result = workspace.applyWorld(
                        workspace.localEditorSession(),
                        current->name,
                        current->revision,
                        "editor-construction-" +
                            std::to_string(current->revision),
                        sequence);

                    worldForgeStatus_ =
                        result.value("ok", false)
                        ? "Construction updated"
                        : result.value("message",
                                       "Construction rejected");
                };

                const auto apply = [&](WorldCommand command) {
                    applyBatch({std::move(command)});
                };

                constexpr const char* surfaceOps[]{
                    "Paint underlay",
                    "Paint overlay",
                    "Clear surface",
                    "Set shape",
                    "Rotate surface",
                    "Set flags"
                };

                static int surfaceOperation = 0;

                ImGui::Combo("Surface operation",
                    &surfaceOperation, surfaceOps, 6);

                ImGui::InputInt("Surface value",
                    &worldEditValue_);

                if (ImGui::Button("Apply surface")) {
                    apply(EditSurface{
                        static_cast<SurfaceOperation>(
                            surfaceOperation),
                        area,
                        worldEditValue_
                    });
                }

                ImGui::SeparatorText("Location placement");

                ImGui::InputInt("Location definition",
                    &worldEditDefinition_);

                if (state_.selection.type ==
                        CacheTreeNodeType::Location &&
                    state_.selection.definitionId >= 0 &&
                    state_.selection.definitionId <= 65535) {

                    if (ImGui::Button("Use explorer asset")) {
                        worldEditDefinition_ =
                            state_.selection.definitionId;
                    }
                }


                ImGui::SliderInt("Rotation",
                    &worldEditTurn_, 0, 3);

                if (ImGui::Button("Place location")) {
                    if (worldEditDefinition_ < 0 ||
                        worldEditDefinition_ > 65535) {
                        worldForgeStatus_ =
                            "Invalid location definition";
                    } else {
                        apply(PlaceLocation{
                            static_cast<std::uint16_t>(
                                worldEditDefinition_),
                            {area.x, area.y, area.plane},
                            10,
                            static_cast<std::uint8_t>(
                                worldEditTurn_)
                        });
                    }
                }
            }


            ImGui::SeparatorText("Object manipulation");

            if (state_.activeMap) {
                const auto current = workspace.worldRevision();
                const auto& session =
                    workspace.worldInspection(current->name).session();

                const auto tile = selectedWorldTile();

                ImGui::InputInt2("Translation X/Y",
                    worldTranslation_.data());

                std::optional<std::uint64_t> picked;

                if (state_.selectedMapLocationOrdinal) {
                    const auto placement = session.placementAt(
                        state_.activeMap->indexEntry.regionId,
                        *state_.selectedMapLocationOrdinal);

                    if (placement)
                        picked = static_cast<std::uint64_t>(
                            placement->id);
                }

                if (picked)
                    ImGui::Text("Selected object: %llu",
                        static_cast<unsigned long long>(*picked));
                else
                    ImGui::TextUnformatted(
                        "Select an object in the viewport.");

                const auto manipulate =
                    [&](PlacementOperation operation) {
                    const auto x = worldEditArea_[0];
                    const auto y = worldEditArea_[1];

                    const auto dx = worldTranslation_[0];
                    const auto dy = worldTranslation_[1];

                    if (x < 0 || x > 16383 ||
                        y < 0 || y > 16383 ||
                        dx < -16383 || dx > 16383 ||
                        dy < -16383 || dy > 16383 ||
                        x + dx < 0 || x + dx > 16383 ||
                        y + dy < 0 || y + dy > 16383) {
                        worldForgeStatus_ =
                            "Invalid object coordinates";
                        return;
                    }

                    const int plane =
                        static_cast<int>(state_.mapPlane);

                    SelectWorld selection{
                        WorldSelectionKind::Locations,
                        "editor-selection"
                    };

                    if (picked) {
                        selection.placementIds.push_back(*picked);
                    } else {
                        selection = SelectWorld{
                            WorldSelectionKind::Locations,
                            "editor-selection",
                            WorldArea{
                                x,y,
                                worldEditArea_[2],
                                worldEditArea_[3],
                                plane
                            }
                        };
                    }

                    const CommandSequence sequence{
                        session.target(),
                        {
                            WorldCommand{std::move(selection)},
                            WorldCommand{EditPlacements{
                                operation,
                                "editor-selection",
                                {x,y,plane},
                                {x+dx,y+dy,plane},
                                worldEditTurn_,
                                "Editor group"
                            }}
                        }
                    };

                    const auto result = workspace.applyWorld(
                        workspace.localEditorSession(),
                        current->name,
                        current->revision,
                        "editor-object-" +
                            std::to_string(current->revision),
                        sequence);

                    worldForgeStatus_ =
                        result.value("ok",false)
                        ? "Object operation applied"
                        : result.value("message",
                                       "Object operation rejected");
                };

                if (tile && ImGui::Button("Use tile as pivot")) {
                    worldEditArea_[0] = tile->x;
                    worldEditArea_[1] = tile->y;
                }

                if (ImGui::Button("Move"))
                    manipulate(PlacementOperation::Move);

                ImGui::SameLine();

                if (ImGui::Button("Rotate"))
                    manipulate(PlacementOperation::Rotate);

                ImGui::SameLine();

                if (ImGui::Button("Duplicate"))
                    manipulate(PlacementOperation::Duplicate);

                if (ImGui::Button("Group"))
                    manipulate(PlacementOperation::Group);

                ImGui::SameLine();

                if (ImGui::Button("Ungroup"))
                    manipulate(PlacementOperation::Ungroup);

                ImGui::BeginDisabled(!picked.has_value());

                if (ImGui::Button("Delete selected object"))
                    ImGui::OpenPopup("Confirm object deletion");

                ImGui::EndDisabled();

                if (ImGui::BeginPopupModal(
                        "Confirm object deletion", nullptr,
                        ImGuiWindowFlags_AlwaysAutoResize)) {
                    ImGui::TextUnformatted(
                        "Remove the selected object from the draft?");

                    if (ImGui::Button("Delete") && picked) {
                        manipulate(PlacementOperation::Remove);
                        ImGui::CloseCurrentPopup();
                    }

                    ImGui::SameLine();

                    if (ImGui::Button("Cancel"))
                        ImGui::CloseCurrentPopup();

                    ImGui::EndPopup();
                }
            }

            ImGui::SeparatorText("Transaction history");

            ImGui::Text("Applied transactions: %zu", cursor);
            ImGui::Text("Total transactions: %zu", authors.size());

            if (cursor > 0 && cursor <= authors.size()) {
                const auto author =
                    authors.at(cursor - 1).template get<std::string>();
                ImGui::Text("Latest edit: %s", author.c_str());
            }

            if (cursor < authors.size()) {
                const auto author =
                    authors.at(cursor).template get<std::string>();
                ImGui::Text("Next redo: %s", author.c_str());
            }

            ImGui::Separator();
        });

        {
            if (ImGui::Button("Add selected region to shared world")) {
                try {
                    openSharedWorld();
                } catch (const std::exception& error) {
                    worldForgeStatus_ = error.what();
                }
            }

            ImGui::Text("Shared revision: %llu",
                static_cast<unsigned long long>(sharedRevision_));

            ImGui::TextWrapped("%s", worldForgeStatus_.c_str());
        }
        ImGui::End();
        return;
    }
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
