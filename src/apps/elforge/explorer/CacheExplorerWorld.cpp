#include <iostream>
#include <filesystem>
#include "explorer/CacheExplorer.h"

#include <imgui.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <stdexcept>

#include "command/CommandExecutor.h"
#include "live/LiveWorkspace.h"
#include "views/map/MapView.h"
#include "world/PlaytestSpawn.h"
#include "cache/NativeLayout.h"

namespace eld::elforge {

std::optional<eld::world::TerrainLayerPosition>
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

    return eld::world::TerrainLayerPosition{
        origin.x + tile.x,
        origin.y + tile.y,
        static_cast<int>(tile.plane)
    };
}

std::optional<eld::world::TilePosition> CacheExplorer::selectedPlayTile() const
{
    if (state_.gameplaySpawnMode && state_.studioWorldCanvas && state_.activeMap)
        return state_.gameplaySpawnDestination;
    const auto selected = selectedWorldTile();
    if (!selected) return std::nullopt;
    return forge::playtestSpawn(state_.activeMap->region,*selected);
}

CacheExplorer::PlaytestReview
CacheExplorer::preparePlaytestSnapshot(
    const std::filesystem::path& source, bool committed, const std::string& profile,
    std::uint64_t previewId, const std::string& agent)
{
    using namespace eld::forge;

    if (previewId && (committed || !authoringHost_))
        throw std::runtime_error("Linked previews require a hosted working playtest.");
    if (authoringHost_) {
        live::ProjectView working;
        nlohmann::json status, gameplay;
        if (!authoringHost_->tryAccess([&](auto& workspace) {
            // Pin both halves at one instant. The expensive private copy runs
            // after releasing the live host lock.
            status = workspace.status();
            if (previewId)
                working = workspace.previewView(previewId,agent.empty() ?
                    status.at("local_editor").get<std::string>() : agent);
            else working = committed ? workspace.committedProjectView() : workspace.projectView();
            gameplay = workspace.run({{"op","gameplay"},{"action","inspect"},
                {"session",workspace.localEditorSession()},
                {"world",gameplayWorld_},{"profile",profile}});
            if (!gameplay.value("ok",false))
                throw std::runtime_error(gameplay.value("message","Cannot read gameplay profile"));
        })) throw std::runtime_error("Forge is busy. Retry project playtest.");
        // The working cache already omits records it could not encode.
        // Preserve every diagnostic for explicit review before starting play.
        std::vector<PlaytestIssue> omitted;
        for (const auto& diagnostic : working.diagnostics) {
            PlaytestIssue issue{{}, diagnostic};
            for (const auto& [name, draft] : status.at("drafts").items()) {
                if (draft.at("delivered")) continue;
                if (diagnostic.starts_with(draft.at("document_id").get<std::string>() + ": ")) {
                    // A document can have legacy duplicate drafts. Do not
                    // pretend to know which one failed if the ID is ambiguous.
                    if (!issue.draft.empty()) { issue.draft.clear(); break; }
                    issue.draft = name;
                }
                if (diagnostic.starts_with("Multiple legacy edits for ") &&
                    diagnostic.ends_with(", omitted " + name)) {
                    issue.draft = name;
                    break;
                }
            }
            if (!issue.draft.empty()) {
                const auto prefix = status.at("drafts").at(issue.draft).at("document_id").get<std::string>() + ": ";
                if (issue.reason.starts_with(prefix)) issue.reason.erase(0, prefix.size());
            }
            omitted.push_back(std::move(issue));
        }
        // Private NPC previews are not present in the native cache even when
        // their mesh is encodable. They need a commit to allocate a model ID.
        for (const auto& [npc, overrides] : working.npcOverrides)
            for (const auto& [slot, override] : overrides)
                omitted.push_back({override.draft,
                    "Private NPC component has no committed native model ID. Commit asset to include it in gameplay."});

        // Pin the requested native snapshot. Playtest owns
        // a private temporary copy and never assembles or executes a release.
        auto snapshot = std::make_unique<PlaytestSnapshot>(source,
            PlaytestSnapshot::Publisher{[snapshot = std::move(working.cache)](const auto& destination) {
                namespace fs = std::filesystem;
                const auto& indexes = snapshot->list();
                const auto root = indexes.at(0).path.parent_path();
                if (!fs::create_directory(destination))
                    throw std::runtime_error("Cannot create private playtest cache");
                cache::NativeLayout::copyFiles(root,destination);
                if (cacheFingerprint(destination) != cacheFingerprint(root))
                    throw std::runtime_error("Working cache changed during playtest preparation");
            }});
        if (committed && snapshot->fingerprint() != status.at("committed_snapshot").get<std::string>())
            throw std::runtime_error("Committed cache changed during playtest preparation");
        return {std::move(snapshot), std::move(omitted), std::move(gameplay), working.revision, committed};
    }

    if (!worldSession_ || committed) {
        return {std::make_unique<PlaytestSnapshot>(source,
            PlaytestSnapshot::Publisher{[&](const auto& destination) {
                std::filesystem::create_directory(destination);
                cache::NativeLayout::copyFiles(source,destination);
            }}), {}, nlohmann::json::object(), 0, committed};
    }

    return {std::make_unique<PlaytestSnapshot>(
        source, worldSession_->session()),{}};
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
            ImGui::TextDisabled("Save checkpoints the current draft.");
            ImGui::TextDisabled("Choose playtest settings in Gameplay.");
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
                                workspace.worldRevision(static_cast<std::uint16_t>(state_.selection.regionId));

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
    renderProjectReview();
}

void CacheExplorer::refreshProjectReview() {
    using Json = nlohmann::json;
    projectReview_ = {};
    try {
        Json status;
        if (!authoringHost_ || !authoringHost_->tryAccess([&](auto& workspace) {
                status = workspace.status();
            })) throw std::runtime_error("Forge is busy. Refresh to retry.");

        ProjectReview next;
        next.scenes = std::make_shared<const Json>(status.at("linked_previews"));
        if (const auto tile = selectedWorldTile()) {
            next.anchor[0] = tile->x;
            next.anchor[1] = tile->y;
            next.anchor[2] = tile->sourcePlane;
        }
        next.revision = status.at("commit_revision").get<std::uint64_t>();
        next.change = status.at("change").get<std::uint64_t>();
        next.readyForRelease = status.value("ready_for_release", false);
        const auto& usage = status.at("publication");
        constexpr double MiB = 1024.0 * 1024.0;
        next.steps = usage.at("steps").get<std::size_t>();
        next.planMiB = usage.at("bytes").get<double>() / MiB;
        next.maxPlanMiB = usage.at("max_bytes").get<double>() / MiB;
        next.journalMiB = usage.at("journal_bytes").get<double>() / MiB;
        next.maxJournalMiB = usage.at("max_journal_bytes").get<double>() / MiB;
        const auto& owner = status.at("local_editor");
        next.canCompensate = status.value("can_compensate", false) &&
            status.at("compensation_owner") == owner;
        const auto& history = status.at("commits");
        const auto describe = [](const Json& entry) {
            std::string text = "r" + entry.at("commit_revision").dump() + " · " +
                entry.at("agent").get<std::string>();
            text += entry.at("kind") == "compensate" ? " reversed " : " committed ";
            const auto& names = entry.at("drafts");
            for (std::size_t i = 0; i < names.size(); ++i) {
                if (i == 4) return text + " and " + std::to_string(names.size()-i) + " more";
                if (i) text += ", ";
                text += names.at(i).get<std::string>();
            }
            return text;
        };
        if (!history.empty()) next.latest = describe(history.back());
        if (next.canCompensate) {
            if (status.contains("compensation_target")) {
                for (const auto& entry : history)
                    if (entry.at("commit_revision") == status.at("compensation_target"))
                        next.undoTarget = describe(entry);
            }
            if (next.undoTarget.empty())
                next.undoTarget = "Latest active commit at project revision " + std::to_string(next.revision);
        }

        for (const auto& [name, draft] : status.at("drafts").items()) {
            if (draft.at("owner") != owner || draft.value("delivered", false)) continue;
            const auto& target = draft.at("target");
            const auto type = target.at("type").get<std::string>();
            auto label = target.value("family", type);
            if (target.contains("id")) label += " #" + target.at("id").dump();
            if (const auto link = draft.find("npc_link"); link != draft.end() && link->is_object()) {
                // Opening the editor and undoing the first command both leave
                // the original native reference intact. Nothing to deliver yet.
                if (!link->value("active",false)) continue;
                label = "NPC #" + link->at("id").dump() +
                    (link->at("part") == "head" ? " · Dialogue head " : " · Body model ") +
                    std::to_string(link->at("slot").get<unsigned>() + 1) + " · Private copy";
            }
            const bool world = type == "world";
            if (world && !draft.value("history_cursor", std::size_t{0}) && name != sharedDraft_) continue;
            if (world) label = "Map · regions " + target.at("regions").dump();
            ProjectReview::Member item{name, label, draft.at("revision").get<std::uint64_t>(), world};
            item.generation = draft.at("generation").get<std::uint64_t>();
            item.family = target.value("family", type);
            if (type == "new_model" || type == "import_model") item.family = "model";
            if (target.contains("destination")) item.family = target.at("destination").value("type",type);
            auto options=Json::object();
            for (const auto& [key, doc] : auxiliaryDocuments_) {
                if (doc.name==name && doc.revision==item.revision) options=doc.canvas.options();
            }
            const auto modelKey=std::string(ModelDraftPrefix)+name;
            if (explorerDisplayedKey_==modelKey) options=modelView_.tools.options();
            else if (const auto it=explorerDocumentViews_.find(modelKey);it!=explorerDocumentViews_.end())
                options=it->second.model.tools.options();
            if (!options.empty()) item.options=std::make_shared<const Json>(std::move(options));
            next.members.push_back(std::move(item));
        }
        next.available = true;
        projectReview_ = std::move(next);
    } catch (const std::exception& error) {
        projectReview_.message = error.what();
    }
}

void CacheExplorer::captureLinkedMap(std::uint64_t id, const std::string& map) {
    using Json = nlohmann::json;
    auto& review = projectReview_;
    review.picture.reset();
    if (!thumbnailRenderer_) throw std::runtime_error("Open the editor viewport before capturing.");
    const auto [x,y,plane] = review.anchor;
    if (x < 0 || x >= 16384 || y < 0 || y >= 16384 || plane < 0 || plane > 3)
        throw std::runtime_error("Choose a valid map tile and plane.");
    Json spec{{"preview_id",id},{"style","software_preview"},{"view","orbit"},
              {"width",720u},{"height",405u},{"orbit_yaw",.65},{"orbit_pitch",.67},{"plane",unsigned(plane)}};
    std::pair<forge::CaptureScene,forge::CaptureRequest> scene;
    if (!authoringHost_ || !authoringHost_->tryAccess([&](auto& workspace) {
            const auto& regions = workspace.worldInspection(map).session().target().regions;
            const auto region = x / 64 * 256 + y / 64;
            if (std::ranges::find(regions,region) != regions.end()) {
                spec["region"] = unsigned(region);
                spec["focus_tile"] = {{"x",unsigned(x)},{"y",unsigned(y)},{"source_plane",unsigned(plane)}};
                spec["distance"] = 12;
            }
            scene = workspace.prepareCapture({{"op","capture"},{"session",workspace.localEditorSession()},
                                              {"draft",map},{"capture",spec}});
        })) throw std::runtime_error("Forge is busy. Retry the snapshot.");
    // Release the workspace before rendering the immutable scene.
    const auto image = forge::capture(scene.first,scene.second).color;
    std::shared_ptr<SDL_Texture> texture(SDL_CreateTexture(thumbnailRenderer_,SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_STATIC,image.width,image.height),SDL_DestroyTexture);
    if (!texture || !SDL_UpdateTexture(texture.get(),nullptr,image.bytes().data(),image.width*4))
        throw std::runtime_error(SDL_GetError());
    review.picture = std::move(texture);
    review.caption = map + " · " + scene.first.revision.substr(0,12) +
        (spec.contains("focus_tile") ? " · " + std::to_string(x) + ", " + std::to_string(y) : " · overview");
}

void CacheExplorer::renderProjectReview() {
    using Json = nlohmann::json;
    ImGui::SameLine();
    ImGui::BeginDisabled(!authoringHost_);
    if (ImGui::Button("Project changes…")) {
        refreshProjectReview();
        ImGui::OpenPopup("ProjectChanges");
    }
    ImGui::EndDisabled();
    if (!ImGui::BeginPopup("ProjectChanges")) return;
    auto& review = projectReview_;
    const auto width = std::min(510.f, ImGui::GetMainViewport()->WorkSize.x * .78f);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
    if (ImGui::SmallButton("Refresh")) refreshProjectReview();

    Json request;
    if (review.available) {
        ImGui::SameLine();
        ImGui::Text("Committed revision %llu", static_cast<unsigned long long>(review.revision));
        if (!review.latest.empty()) ImGui::TextWrapped("%s", review.latest.c_str());
        ImGui::TextDisabled("%zu active steps · Plan %.2f / %.0f MiB · Journal %.2f / %.0f MiB",
            review.steps, review.planMiB, review.maxPlanMiB, review.journalMiB, review.maxJournalMiB);
        if (review.planMiB >= .8 * review.maxPlanMiB || review.journalMiB >= .8 * review.maxJournalMiB)
            ImGui::TextWrapped("Storage is near its limit. Back up the host state before starting a large build.");
        if (review.scenes && !review.scenes->empty()) {
            ImGui::SeparatorText("Linked previews");
            for (const auto& scene : *review.scenes) {
                const auto id = scene.at("preview_id").dump();
                ImGui::PushID(id.c_str());
                ImGui::TextWrapped("%s · %s · %s",scene.at("owner").get_ref<const std::string&>().c_str(),
                    scene.at("maps").dump().c_str(),scene.at("dirty").get<bool>() ? "Refresh on next use" : "Ready");
                for (const auto& map : scene.at("maps")) {
                    ImGui::PushID(map.get_ref<const std::string&>().c_str());
                    if (ImGui::SmallButton(("View " + map.get<std::string>()).c_str())) {
                        try {
                            captureLinkedMap(scene.at("preview_id").get<std::uint64_t>(),map.get<std::string>());
                            review.message.clear();
                        } catch (const std::exception& error) { review.message=error.what(); }
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton(("Audit " + map.get<std::string>()).c_str()))
                        request = {{"op","inspect"},{"draft",map},{"query","audit"},
                            {"arguments",{{"preview_id",scene.at("preview_id")},{"plane",review.anchor[2]},{"limit",4}}}};
                    ImGui::PopID();
                }
                if (ImGui::SmallButton("Close preview"))
                    request = {{"op","preview_clear"},{"preview_id",scene.at("preview_id")}};
                ImGui::PopID();
            }
            ImGui::TextWrapped("View uses the selected tile or a region overview. Choose Gameplay → Linked preview to play.");
        }
        ImGui::SeparatorText("Your drafts");
        if (review.members.empty()) {
            ImGui::TextDisabled("No open assets or pending world edits");
        } else {
            ImGui::TextWrapped("Commit only selected revisions. Assets are sealed; map documents stay editable.");
            const auto height = ImGui::GetFrameHeightWithSpacing() *
                static_cast<float>(std::min<std::size_t>(review.members.size(), 6));
            if (ImGui::BeginChild("##ReviewMembers", {width, height})) {
                for (auto& item : review.members) {
                    const auto label = item.name + " · " + item.description +
                        " · r" + std::to_string(item.revision) + (item.options ? " · conversion" : "");
                    ImGui::Checkbox(label.c_str(), &item.selected);
                }
            }
            ImGui::EndChild();

            for (const auto& item : review.members) if (item.selected && item.options) {
                ImGui::TextWrapped("%s · native conversion",item.name.c_str());
                for (const auto& [key,value] : item.options->items())
                    ImGui::TextWrapped("%s = %s",key.c_str(),value.dump().c_str());
            }
            const bool pending = pendingDefinitionTransaction_ || state_.worldEditor.pendingStroke ||
                state_.sharedTransformDrag || state_.studioPendingMove;
            const auto selected = std::ranges::count(review.members, true, &ProjectReview::Member::selected);
            // Build the same symbolic member list for both actions. Preview
            // does not assign permanent IDs or alter any of these documents.
            const auto one = [&](std::string_view family) -> std::string {
                std::string name;
                for (const auto& item : review.members) if (item.selected && item.family == family) {
                    if (!name.empty()) return {};
                    name = item.name;
                }
                return name;
            };
            const auto texture = one("texture"), model = one("model");
            const auto location = one("location"), map = one("world");
            const auto links = !texture.empty() + !model.empty() + !location.empty() + !map.empty();
            const bool chain = selected == links && links >= 2 &&
                (texture.empty() || !model.empty()) && (map.empty() || !location.empty());
            if (chain) {
                ImGui::Checkbox("Link selected scenery", &review.link);
                if (review.link) {
                    if (!texture.empty()) {
                        ImGui::TextWrapped("Apply %s to every face of a mesh in %s.",texture.c_str(),model.c_str());
                        ImGui::InputText("Mesh name",review.mesh,sizeof(review.mesh));
                    }
                    if (!model.empty() && !location.empty())
                        ImGui::TextWrapped("Replace the models in %s with %s.",location.c_str(),model.c_str());
                    if (!map.empty()) {
                        ImGui::TextWrapped("Place %s on %s as shape 10.",location.c_str(),map.c_str());
                        ImGui::InputInt3("X / Y / plane",review.anchor);
                        ImGui::SliderInt("Quarter turns",&review.rotation,0,3);
                    }
                }
            } else review.link = false;
            const bool needsMesh = review.link && !texture.empty() && !review.mesh[0];
            ImGui::BeginDisabled(pending || selected == 0 || selected > 32 || needsMesh);
            const bool preview = ImGui::Button("Preview selected");
            ImGui::SameLine();
            if (ImGui::Button("Commit selected") || preview) {
                auto members = Json::array();
                for (const auto& item : review.members) {
                    if (!item.selected) continue;
                    Json member{{"draft",item.name},{"revision",item.revision},{"generation",item.generation}};
                    if (item.options) member["options"] = *item.options;
                    if (review.link && item.name == model && !texture.empty()) {
                        const Json choose{{"type","select_geometry"},{"mesh",std::string(review.mesh)},
                            {"element","face"},{"query",{{"type","all"}}},{"save_as","linkedSurface"}};
                        const Json paint{{"type","retexture"},{"selection","linkedSurface"},
                            {"texture",{{"ref",texture},{"kind","texture"}}},{"prepare_native",true},{"fit_missing_uvs",true}};
                        member["commands"] = Json::array({choose,paint});
                    } else if (review.link && item.name == location && !model.empty()) {
                        const Json record{{"id",{{"ref",model},{"kind","model"}}},{"type",nullptr}};
                        const Json bind{{"type","definition.set"},{"fields",{{"models",Json::array({record})}}}};
                        member["commands"] = Json::array({bind});
                    } else if (review.link && item.name == map) {
                        const Json place{{"type","place"},{"shape",10},{"rotation",review.rotation},
                            {"definition",{{"ref",location},{"kind","location"}}},
                            {"anchor",{review.anchor[0],review.anchor[1],review.anchor[2]}}};
                        member["commands"] = Json::array({place});
                    }
                    members.push_back(std::move(member));
                }
                request = {{"op",preview ? "preview_set" : "commit_set"},{"members",std::move(members)}};
            }
            ImGui::EndDisabled();
            const auto world = std::ranges::find_if(review.members,[&](const auto& member) {
                return member.world && member.name == sharedDraft_ &&
                    state_.selection.type == CacheTreeNodeType::MapRegion &&
                    sharedRenderedRegion_ == state_.selection.regionId;
            });
            if (world != review.members.end()) {
                ImGui::SameLine();
                ImGui::BeginDisabled(pending);
                if (ImGui::Button("Commit current map")) {
                    request = {{"op","deliver"},{"draft",world->name},{"revision",world->revision}};
                }
                ImGui::EndDisabled();
            }
            if (pending) ImGui::TextDisabled("Finish the current edit and refresh before committing.");
            if (selected > 32) ImGui::TextDisabled("Select at most 32 drafts per commit.");
        }
        ImGui::SeparatorText("Committed project");
        ImGui::BeginDisabled(!review.canCompensate);
        ImGui::PushID(std::to_string(review.revision).c_str());
        if (ImGui::Button("Undo project commit…")) ImGui::OpenPopup("Compensate");
        if (ImGui::BeginPopup("Compensate")) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 360.f);
            ImGui::TextWrapped("%s", review.undoTarget.c_str());
            ImGui::TextWrapped("Reverse this commit? Forge records the reversal as a new project revision.");
            ImGui::PopTextWrapPos();
            if (ImGui::Button("Confirm undo")) {
                request = {{"op","compensate"}};
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
        ImGui::EndDisabled();

        ImGui::SameLine();
        ImGui::BeginDisabled(!review.readyForRelease);
        if (ImGui::Button("Prepare release review")) request = {{"op","prepare_release"}};
        ImGui::EndDisabled();
        if (review.readyForRelease)
            ImGui::TextWrapped("Review includes committed records only. A separate publisher account must approve the release.");
        else
            ImGui::TextWrapped("Release review requires committed records and a project directory.");
    }

    // Submit after rendering the snapshot so refresh cannot invalidate a row in use.
    if (!request.is_null()) {
        try {
            const auto op = request.at("op").get<std::string>();
            request["id"] = "editor-" + op + "-" + std::to_string(review.change);
            request["commit_revision"] = review.revision;
            Json result;
            if (!authoringHost_ || !authoringHost_->tryAccess([&](auto& workspace) {
                    request["session"] = workspace.localEditorSession();
                    result = workspace.run(request);
                })) throw std::runtime_error("Forge is busy. Retry the operation.");
            if (!result.value("ok",false))
                throw std::runtime_error(result.value("message","Project request rejected") + ". Refresh to review changes.");

            if (op == "preview_set" || op == "preview_clear") {
                Json scenes;
                if (authoringHost_->tryAccess([&](auto& workspace){scenes = workspace.previewList();}))
                    review.scenes = std::make_shared<const Json>(std::move(scenes));
                review.picture.reset();
                review.message = op == "preview_set" ?
                    "Staged preview " + result.at("preview_id").dump() + ". Open Gameplay to play it." : "Preview closed.";
            } else if (op == "inspect") {
                const auto& audit = result.at("result");
                review.message = "Scenery checked on plane " + audit.at("plane").dump() + " · " +
                    audit.at("total").dump() + " findings";
                for (const auto& item : audit.at("findings")) {
                    const auto& pos = item.contains("anchor") ? item.at("anchor") : item.at("tile");
                    review.message += "\n" + item.at("kind").get<std::string>() + " " + pos.dump();
                }
            } else if (op == "prepare_release") {
                review.message = "Prepared revision " + result.at("commit_revision").dump() +
                    "\n" + result.at("manifest").get<std::string>() +
                    "\nSource " + result.at("source_snapshot").get<std::string>() +
                    "\nCandidate " + result.at("candidate_snapshot").get<std::string>() +
                    "\nRun elforge-publish as the publisher to review and approve.";
            } else {
                refreshProjectReview();
                if (review.available)
                    review.message = "Recorded project revision " + result.at("commit_revision").dump();
            }
        } catch (const std::exception& error) {
            review.message = error.what();
        }
    }
    if (review.picture) {
        ImGui::TextDisabled("Snapshot · %s",review.caption.c_str());
        ImGui::Image(reinterpret_cast<ImTextureID>(review.picture.get()), {width, width*9.f/16.f});
    }
    if (!review.message.empty()) ImGui::TextWrapped("%s", review.message.c_str());
    ImGui::PopTextWrapPos();
    ImGui::EndPopup();
}

void CacheExplorer::openSharedWorld()
{
    // Follow attaches in updateSharedWorld. Opening or expanding a region
    // here would change an agent's draft just by observing its viewport.
    if (!state_.activeMap || !authoringHost_ || followingAgent()) return;

    const auto id = state_.activeMap->indexEntry.regionId;

    if (!authoringHost_->tryAccess([&](auto& workspace) {
        sharedSession_ = workspace.localEditorSession();

        auto revision = workspace.worldRevision(id);
        if (!revision) {
            const auto serial = std::to_string(workspace.status().at("change").template get<std::uint64_t>());
            const auto result = workspace.run({
                {"op", "open"},
                {"session", sharedSession_},
                {"id", "editor-open-map-" + serial},
                {"draft", "map-" + std::to_string(id) + "-" + serial},
                {"document", true},
                {"target", {{"type", "world"}, {"regions", nlohmann::json::array({id})}}}
            });
            if (!result.value("ok", false))
                throw std::runtime_error(result.value("message", "Cannot open map document"));
            revision = workspace.worldRevision(id);
        }
        if (!revision) throw std::runtime_error("Map document unavailable");

        sharedRenderedRegion_.reset();
        sharedDraft_ = revision->name;
        sharedRevision_ = revision->revision;
        sharedPreviewRevision_ = revision->previewRevision;
        sharedDraftOpen_ = true;
    })) {
        throw std::runtime_error("Forge is busy; try again");
    }

    worldForgeStatus_ = "Map document opened";
}

void CacheExplorer::updateSharedWorld()
{
    auto& editor = state_.worldEditor;

    try {
        authoringHost_->tryAccess([&](auto& workspace) {
            const auto revision = state_.activeMap
                ? workspace.worldRevision(state_.activeMap->indexEntry.regionId)
                : std::nullopt;

            sharedDraftOpen_ = revision.has_value();
            editor.draftOpen = false;
            editor.editableRegions.clear();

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
                    projectAssets().regions, projectAssets().floors,
                    projectAssets().locations, projectAssets().models,
                    projectModels(), projectTextures());

                auto next = view.build(
                    entry, workspace.worldInspection(revision->name).session().sourceRegion(id), geometry);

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
                editor.undoRequested = editor.redoRequested = false;
                editor.gesture.cancel();
                editor.pendingStroke.reset();
                editor.livePreviewVisible = false;
                editor.previewDabCount = 0;
                state_.selectedMapLocationOrdinal.reset();
                state_.positionOrdinal.reset();
                rebuild(*region);
                const auto saved = explorerDocumentViews_.find(state_.selection.key);
                if (sharedRenderedRegion_ != id && saved != explorerDocumentViews_.end() &&
                    saved->second.worldDraft == revision->name &&
                    saved->second.worldRevision == revision->revision) {
                    studio_.selection = saved->second.placements;
                    state_.selectedMapLocationOrdinal = saved->second.location;
                }
                sharedRenderedRegion_ = id;
            }

            sharedDraft_ = revision->name;
            sharedRevision_ = revision->revision;
            sharedPreviewRevision_ = revision->previewRevision;

            editor.draftOpen = true;
            editor.editableRegions = targets;
            editor.generation = sharedRevision_;

            const bool undo =
                std::exchange(editor.undoRequested, false);
            const bool redo =
                std::exchange(editor.redoRequested, false);

            if (undo || redo) {
                state_.worldClick.reset();
                state_.objectDrag.reset();
                state_.paintStroke.reset();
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

                const auto click = std::move(*state_.worldClick);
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

                            // Bridge locations are drawn on the effective plane.
                            // Forge transforms use the native spawn's source layer.
                            const auto pivot = WorldSession::anchor(*placement);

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

                            auto destination = pivot;
                            if (click.tool == Tool::Move && click.tile) {
                                const auto origin = state_.activeMap->region.origin();
                                destination = {origin.x + click.tile->x,
                                               origin.y + click.tile->y,
                                               int(click.tile->plane)};
                                if (destination == pivot) return;
                            }

                            commands.emplace_back(EditPlacements{
                                operation,
                                "studio-selection",
                                pivot,
                                destination,
                                click.tool == Tool::Rotate ? 1 : 0,
                                "Studio selection"
                            });
                        }
                    }
                } else {
                    studio_.selection.clear();
                }

                if (click.tool == Tool::Paint && click.paint) {
                    commands = click.paint->commands();
                } else if (click.tool == Tool::Place && click.tile) {
                    if (!click.asset) {
                        editor.status = "Choose a location from the asset library";
                        return;
                    }
                    const auto origin = state_.activeMap->region.origin();
                    commands.emplace_back(PlaceLocation{
                        *click.asset,
                        {origin.x + click.tile->x, origin.y + click.tile->y,
                         int(click.tile->plane)},
                        static_cast<std::uint8_t>(click.shape),
                        static_cast<std::uint8_t>(click.rotation)
                    });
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
                    editor.status = click.paint
                        ? "Painted " + std::to_string(click.paint->tiles.size()) +
                            " tiles in one stroke"
                        : "World edit applied";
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

                const auto current = workspace.worldRevision(id);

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

    worldSession_ =
        std::make_unique<eld::forge::WorldInspection>(
            assets_.cache(),
            forge::CommandSequence{
                forge::WorldTarget{{id}}, {}
            });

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

}
