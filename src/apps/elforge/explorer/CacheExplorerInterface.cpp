#include "ui/PropertyTable.h"
#include "editor/DocumentPresentation.h"
#include "authoring/definition/DefinitionProperties.h"
#include <set>
#include "graphics/appearance/FaceSelection.h"
#include "explorer/CacheExplorer.h"
#include "explorer/SpecialistPresentation.h"
#include "explorer/AssetNavigation.h"
#include "live/LiveWorkspace.h"
#include <nlohmann/json.hpp>

#include <imgui.h>
#include "ui/IconButton.h"
#include "ui/SplitPane.h"
#include <algorithm>
#include <optional>
#include <utility>

namespace eld::elforge {
namespace {

std::optional<CacheSelection> renderContainer(const CacheExplorerState& state) {
    const auto* container = selectedContainer(state.rootNode, state.selection);
    if (!container) {
        ImGui::TextWrapped("This group is no longer present in the current cache view.");
        return {};
    }
    const auto& entries = container->children;
    ImGui::TextDisabled("%zu %s", entries.size(), entries.size() == 1 ? "entry" : "entries");
    ImGui::Separator();
    std::optional<CacheSelection> next;
    if (ImGui::BeginChild("##ContainerEntries")) {
        const float rowHeight = ImGui::GetFrameHeight();
        ImGuiListClipper rows;
        rows.Begin(static_cast<int>(entries.size()));
        while (rows.Step()) {
            for (int i = rows.DisplayStart; i < rows.DisplayEnd; ++i) {
                const auto& entry = entries[i];
                ImGui::PushID(entry.key.c_str());
                const auto position = ImGui::GetCursorScreenPos();
                if (ImGui::Selectable("##OpenEntry", false, 0, ImVec2(0, rowHeight)))
                    next = assetnav::selection(entry);
                const auto padding = ImGui::GetStyle().FramePadding;
                ImGui::GetWindowDrawList()->AddText({position.x + padding.x, position.y + padding.y},
                    ImGui::GetColorU32(ImGuiCol_Text), entry.label.c_str());
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s",entry.label.c_str(),entry.key.c_str());
                ImGui::PopID();
            }
        }
    }
    ImGui::EndChild();
    return next;
}

} // namespace


std::optional<std::string> CacheExplorer::documentDraftName(const CacheSelection& selection) const {
    if (selection.type == CacheTreeNodeType::MapRegion && editableRegionDocuments_.contains(selection.key)) {
        if (const auto it = mapDocumentNames_.find(selection.regionId); it != mapDocumentNames_.end())
            return it->second;
    }
    if (isModelDraft(selection)) return selection.key.substr(ModelDraftPrefix.size());
    if (const auto it=sharedDefinitions_.find(selection.key);it!=sharedDefinitions_.end())
        return it->second.name;
    if (const auto it=auxiliaryDocuments_.find(selection.key);it!=auxiliaryDocuments_.end())
        return it->second.name;
    return std::nullopt;
}

const char* CacheExplorer::documentDraftStatus(const std::string& name) const {
    const auto it=documentSaveStates_.find(name);
    if (it==documentSaveStates_.end()) return "Working draft";
    if (!it->second.owned) return "Agent draft";
    if (!it->second.managed) return "Live draft";
    if (it->second.dirty) return "Unsaved changes";
    return "Saved draft";
}

void CacheExplorer::refreshDocumentSaveStates() {
    if (!authoringHost_) return;
    try {
        authoringHost_->tryAccess([&](auto& workspace) {
            const auto status=workspace.status();
            std::map<std::string,DocumentSaveState> next;
            const auto owner=status.at("local_editor");
            mapDocumentNames_.clear();
            pendingHandoffCount_ = 0;
            for (const auto& request : status.at("handoff_requests"))
                if (request.at("owner") == owner) ++pendingHandoffCount_;
            for (const auto& [name,summary]:status.at("drafts").items()) {
                if (summary.value("delivered",false)) continue;
                if (summary.value("independent_world",false))
                    for (const auto& id : summary.at("target").at("regions"))
                        mapDocumentNames_.emplace(id.template get<std::uint16_t>(),name);
                next.emplace(name,DocumentSaveState{summary.value("document_managed",false),
                    summary.value("document_dirty",false),summary.value("document_collaborator_edited",false),
                    summary.at("owner")==owner,summary.at("revision").template get<std::uint64_t>()});
            }
            documentChange_=status.at("change").template get<std::uint64_t>();
            documentCommitRevision_=status.at("commit_revision").template get<std::uint64_t>();
            documentSaveStates_.swap(next);
            if (liveObservation_) {
                observeFollowAuthority(status);
                updateFollow(workspace,status);
            }
        });
    } catch (const std::exception& error) { cacheReloadStatus_=error.what(); }
}

void CacheExplorer::saveCurrentDocument() {
    if (activePlaytestTab()) return;
    const auto name=documentDraftName(state_.selection);
    if (!name || !authoringHost_) {
        if (!authoringHost_) saveStudioAssetDrafts();
        else studioDefinitionStatus_="No editable asset document selected";
        return;
    }
    if (pendingDefinitionTransaction_ && pendingDefinitionTransaction_->key==state_.selection.key)
        flushDefinitionTransaction(true);
    std::uint64_t revision=state_.studioModelRevision;
    if (const auto it=auxiliaryDocuments_.find(state_.selection.key);it!=auxiliaryDocuments_.end()) {
        if (!it->second.fresh) throw std::runtime_error("Wait for the latest asset revision before saving");
        revision=it->second.revision;
    } else if (state_.selection.type == CacheTreeNodeType::MapRegion) {
        if (sharedDraft_ != *name || sharedRenderedRegion_ != state_.selection.regionId)
            throw std::runtime_error("Wait for the latest map revision before saving");
        revision = sharedRevision_;
    } else if (!isModelDraft(state_.selection)) {
        const auto& view=sharedDefinitions_.at(state_.selection.key);
        if (!view.fresh) throw std::runtime_error("Wait for the latest definition revision before saving");
        revision=view.revision;
    }
    if (!authoringHost_->tryAccess([&](auto& workspace) {
        const auto status=workspace.status();
        if (!status.at("drafts").contains(*name) || status.at("drafts").at(*name).value("delivered",false))
            throw std::runtime_error("Document is no longer active");
        if (status.at("drafts").at(*name).at("owner")!=status.at("local_editor"))
            throw std::runtime_error("Take over this draft before saving it");
        const auto result=workspace.run({{"op","save_document"},{"session",workspace.localEditorSession()},
            {"draft",*name},{"revision",revision},{"id","save-document-"+std::to_string(status.at("change").template get<std::uint64_t>())}});
        if (!result.value("ok",false))
            throw std::runtime_error(result.value("message","Save rejected"));
        documentSaveStates_[*name]={true,false,false,true,result.at("revision").template get<std::uint64_t>()};
    })) throw std::runtime_error("Forge busy; retry saving");
    studioDefinitionStatus_=modelForgeStatus_="Document saved";
}

bool CacheExplorer::discardDocument(const CacheSelection& selection, std::uint64_t expectedRevision, bool abandonEntire) {
    const auto name=documentDraftName(selection);
    if (!name || !authoringHost_) return true;
    if (pendingDefinitionTransaction_ && pendingDefinitionTransaction_->key==selection.key)
        return false;
    bool removed=false;
    try {
        if (!authoringHost_->tryAccess([&](auto& workspace) {
            const auto status=workspace.status();
            if (!status.at("drafts").contains(*name) || status.at("drafts").at(*name).at("owner")!=status.at("local_editor"))
                throw std::runtime_error("Only the draft owner can discard changes");
            const auto result=workspace.run({{"op",abandonEntire ? "abandon_document" : "discard_document"},{"session",workspace.localEditorSession()},
                {"draft",*name},{"revision",expectedRevision},{"id","discard-document-"+std::to_string(status.at("change").template get<std::uint64_t>())}});
            if (!result.value("ok",false)) throw std::runtime_error(result.value("message","Discard rejected"));
            removed=result.value("removed",false);
        })) throw std::runtime_error("Forge busy; retry discarding this document");
    } catch (const std::exception& error) {
        // Keep the tab open if a collaborator or revision prevents discard.
        cacheReloadStatus_=studioDefinitionStatus_=modelForgeStatus_=error.what();
        return false;
    }
    if (removed && selection.type == CacheTreeNodeType::MapRegion) {
        for (auto it = mapDocumentNames_.begin(); it != mapDocumentNames_.end();) {
            if (it->second != *name) { ++it; continue; }
            if (const auto* node = assetnav::find(state_.rootNode,{eld::asset::AssetKind::Region,it->first}))
                editableRegionDocuments_.erase(assetnav::selection(*node).key);
            it = mapDocumentNames_.erase(it);
        }
        sharedRenderedRegion_.reset();
        sharedDraftOpen_ = false;
    }
    documentSaveStates_.erase(*name);
    if (sharedModelName_==*name) {
        if (removed) sharedModelName_.clear();
        sharedModelPreviewRevision_=UINT64_MAX;
        state_.studioElements.clear();
        state_.studioPendingMove.reset();
        state_.sharedTransformDrag.reset();
    }
    studioDefinitionDrafts_.erase(selection.key);
    if (removed) {
        explorerOriginalKey_.clear();
        explorerOriginalDefinition_.reset();
        sharedDefinitions_.erase(selection.key);
        auxiliaryDocuments_.erase(selection.key);
        std::erase_if(studioCreatedAssets_,[&](const auto& asset){return asset.key==selection.key;});
        if (newDefinitionModelPrompt_==selection.key) newDefinitionModelPrompt_.reset();
        // Synthetic documents no longer have a backing draft.
        if (isModelDraft(selection) || selection.key.starts_with("studio/draft/") || selection.key.starts_with("forge/shared-asset/")) {
            std::erase_if(explorerHistory_,[&](const auto& asset){return asset.key==selection.key;});
            explorerHistoryIndex_=explorerHistory_.empty()?0:
                std::min(explorerHistoryIndex_,explorerHistory_.size()-1);
            closeDocumentTab(selection.key);
        }
    } else if (const auto it=sharedDefinitions_.find(selection.key);it!=sharedDefinitions_.end()) {
        it->second.fresh=false;
        it->second.previewRevision=UINT64_MAX;
    }
    auxiliaryPreviewRevision_=UINT64_MAX;
    hexInspector_.invalidate();
    cacheReloadStatus_=abandonEntire ? "Draft abandoned" : "Unsaved changes discarded";
    return true;
}

void CacheExplorer::closeDocumentTab(const std::string& key) {
    for (std::size_t i = 0; i < explorerTabs_.size(); ++i) {
        if (explorerTabs_[i].selection.key != key) continue;
        if (key == state_.selection.key) {
            detachFollow();
            cancelModelRequest();
        }
        explorerDocumentViews_.erase(key);
        explorerTabs_.close(i, state_.selection);
        return;
    }
}

void CacheExplorer::requestDraftClose(const CacheSelection& selection) {
    if (const auto name = documentDraftName(selection)) {
        if (const auto found = documentSaveStates_.find(*name); found != documentSaveStates_.end()) {
            pendingDraftClose_ = PendingDraftClose{selection, *name, found->second.revision,
                found->second.owned, found->second.collaboratorEdited};
            openDraftCloseDialog_ = true;
            draftCloseError_.clear();
            return;
        }
    }
    closeDocumentTab(selection.key);
}

void CacheExplorer::openPlaytestTab(std::uint64_t id, std::string label) {
    detachFollow();
    cancelModelRequest();
    explorerTabs_.openPlaytest(state_.selection, id, std::move(label));
}

void CacheExplorer::pinCurrentDocument() {
    explorerTabs_.open(state_.selection, DocumentTabKind::Pinned);
}

void CacheExplorer::beginModelRequest(eld::studio::Workspace context) {
    // Activation clears world picks before the new draft has a key.
    rememberExplorerDocument();
    explorerDisplayedKey_.clear();
    cancelModelRequest();
    studio_.activate(context);
}

void CacheExplorer::cancelModelRequest() {
    pendingNpcModel_.reset();
    studioRequestedModelDraft_.reset();
    studioRequestedNativeModel_.reset();
}

void CacheExplorer::browseCurrentDocument() {
    detachFollow();
    cancelModelRequest();
    explorerTabs_.open(state_.selection, DocumentTabKind::Browse);
}

void CacheExplorer::selectFollowDocument(const CacheSelection& selection) {
    if (state_.selection.key != selection.key) cancelModelRequest();
    explorerTabs_.follow(state_.selection, selection);
}

void CacheExplorer::leaveFollowDocument() {
    cancelModelRequest();
    explorerTabs_.leaveFollow(state_.selection);
}

void CacheExplorer::renderCacheExplorerUi() {
    followAuthority_.reset();
    if (liveObservation_) liveObservation_->readChanges(followSnapshot_);
    refreshDocumentSaveStates();
    auto* viewport = ImGui::GetMainViewport();

    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);

    constexpr auto flags =
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse;

    ImGui::Begin("ElForge Editor", nullptr, flags);

    ImGui::BeginDisabled(!authoringHost_);
    renderAssetActions();
    ImGui::SameLine();
    if (ImGui::Button("Drafts",ImVec2(0,24))) {
        detachFollow();
        ImGui::OpenPopup("##SharedDrafts");
    }
    if (ImGui::BeginPopup("##SharedDrafts")) {
        if (const auto name=documentDraftName(state_.selection)) {
            const auto saved=documentSaveStates_.find(*name);
            if (saved != documentSaveStates_.end() &&
                ImGui::MenuItem("Abandon entire draft…", nullptr, false, saved->second.owned))
                requestDraftClose(state_.selection);
            if (saved!=documentSaveStates_.end() && saved->second.owned && saved->second.dirty) {
                const auto revision=saved->second.revision;
                // A change of document or revision invalidates an open confirmation.
                const auto scope=*name+"@"+std::to_string(revision);
                ImGui::PushID(scope.c_str());
                if (ImGui::BeginMenu("Discard unsaved changes",!pendingDefinitionTransaction_)) {
                    ImGui::Text("Draft %s · r%llu",name->c_str(),static_cast<unsigned long long>(revision));
                    if (saved->second.collaboratorEdited) {
                        ImGui::TextUnformatted("Save the collaborator's changes before discarding.");
                    } else {
                        ImGui::TextUnformatted("Restore the last save or remove this unsaved draft?");
                        if (ImGui::MenuItem("Confirm discard"))
                            discardDocument(state_.selection,revision);
                    }
                    ImGui::EndMenu();
                }
                ImGui::PopID();
                ImGui::Separator();
            }
        }
        renderSharedDraftMenu();
        ImGui::EndPopup();
    }
    ImGui::EndDisabled();
    if (pendingHandoffCount_) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.f,.8f,.35f,1.f),"%u handoff request(s) in Drafts",pendingHandoffCount_);
    }
    renderStudioProjectMenu();
    ImGui::SameLine();
    if (ImGui::Button("References")) {
        detachFollow();
        cancelModelRequest();
        pinCurrentDocument();
        state_.selection = CacheSelection{.label="References",.key=ReferencePanel::TabKey};
        pinCurrentDocument();
    }
    ImGui::SameLine();
    if (ImGui::Button("Tools")) ImGui::OpenPopup("##SpecializedTools");
    if (ImGui::BeginPopup("##SpecializedTools")) {
        references_.cameraMenu(state_);
        if (ImGui::MenuItem("Definition recipes")) definitionForgeOpen_=true;
        ImGui::EndPopup();
    }
    renderFollowControls();
    if (!cacheReloadStatus_.empty() && cacheReloadStatus_ != "Cache views refreshed") {
        ImGui::SameLine();
        ImGui::TextWrapped("%s",cacheReloadStatus_.c_str());
    }

    ImGui::Separator();

    const auto available =
        ImGui::GetContentRegionAvail();

    const float gap =
        ImGui::GetStyle().ItemSpacing.x;

    const float navigationWidth = std::clamp(
        explorerNavigationWidth_,
        100.f,
        std::max(100.f, available.x * 0.45f));

    // Navigation: semantic assets or physical cache.
    const bool browserWasOpen=explorerNavigationOpen_;
    if (browserWasOpen) {
        ImGui::BeginChild(
            "ExplorerNavigation",
            ImVec2(navigationWidth, available.y),
            true);

        if (ui::iconButton("CollapseBrowser",ui::Icon::ChevronLeft,"Collapse browser",ImVec2(24,22)))
            explorerNavigationOpen_=false;
        ImGui::SameLine();
        if (ImGui::RadioButton(
                "Assets", explorerCatalogView_))
            explorerCatalogView_ = true;

        ImGui::SameLine();

        if (ImGui::RadioButton(
                "Cache", !explorerCatalogView_))
            explorerCatalogView_ = false;

        ImGui::SameLine();
        if (ui::iconButton(
                "ReloadCache", ui::Icon::Restart,
                "Reload native cache", ImVec2(28, 24))) {
            cacheReloadRequested_ = true;
            hexInspector_.invalidate();
            relationshipsPanel_.invalidate();
        }

        ImGui::Separator();

        const auto navigationSpace =
            ImGui::GetContentRegionAvail();

        const auto previous = state_.selection.key;
        if (explorerCatalogView_)
            assetBrowser_.render(
                state_, assetCatalogPath(),
                navigationSpace.x, navigationSpace.y, true);
        else
            treePanel_.render(
                state_,
                navigationSpace.x, navigationSpace.y);

        if (previous != state_.selection.key) browseCurrentDocument();

        ImGui::EndChild();
        ImGui::SameLine();

        explorerNavigationWidth_ =
            ui::horizontalSplitter(
                "##navigationSplitter",
                navigationWidth,
                available.y,
                100.f,
                std::max(100.f, available.x * 0.45f));

        ImGui::SameLine();
    }

    if (!browserWasOpen) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(2,2));
        ImGui::BeginChild("##CollapsedBrowser",ImVec2(24,available.y),true);
        ImGui::PopStyleVar();
        if (ui::iconButton("ExpandBrowser",ui::Icon::ChevronRight,"Open browser",ImVec2(18,22)))
            explorerNavigationOpen_=true;
        ImGui::EndChild();
        ImGui::SameLine();
    }

    // Explicitly opened drafts and newly created assets get their own tabs.
    if (!explorerTabs_.contains(state_.selection.key)) pinCurrentDocument();

    const auto pendingModel = [&] {
        return studioRequestedNativeModel_.has_value() ||
            studioRequestedModelDraft_.has_value();
    };
    const auto presentation = [&] {
        return documentPresentation(state_.selection,pendingModel(),
            editableRegionDocuments_.contains(state_.selection.key));
    };
    const auto synchronizeDocument = [&] {
        const auto document=presentation();
        if (explorerDisplayedKey_ != state_.selection.key) {
            rememberExplorerDocument();
            explorerDisplayedKey_.clear();
        }
        setDocumentInspection(document==DocumentPresentation::Native);
        if (document==DocumentPresentation::ModelDraft && isModelDraft(state_.selection) &&
            !pendingModel() && state_.selection.key!="forge/shared-model/"+sharedModelName_) {
            studio_.activate(eld::studio::Workspace::Modeling);
            studioRequestedModelDraft_=state_.selection.key.substr(ModelDraftPrefix.size());
        }
        if (document==DocumentPresentation::WorldRegion)
            studio_.activate(eld::studio::Workspace::World);
        // A cancelled or rejected model request leaves the old identity active.
        if (!pendingModel() && explorerDisplayedKey_.empty() && !state_.selection.key.empty() &&
            lastSelectedKey_ == state_.selection.key) restoreExplorerDocument();
    };
    synchronizeDocument();

    // Resolve navigation before rendering asset content.
    if (state_.selection.key != lastSelectedKey_) {
        lastSelectedKey_ = state_.selection.key;
        handleSelectionChanged();
        lastAnimationUpdateMs_ = SDL_GetTicks();
    }

    ImGui::BeginChild(
        "ExplorerContent",
        ImVec2(0, available.y));

    // Asset documents.
    std::optional<std::size_t> closeTab;
    std::optional<std::size_t> activateTab;

    const float previousSelectedCloseWidth =
        ImGui::GetStyle().TabCloseButtonMinWidthSelected;

    const float previousUnselectedCloseWidth =
        ImGui::GetStyle().TabCloseButtonMinWidthUnselected;

    ImGui::GetStyle().TabCloseButtonMinWidthSelected = -1.f;
    ImGui::GetStyle().TabCloseButtonMinWidthUnselected = -1.f;

    if (ImGui::BeginTabBar(
            "ExplorerDocuments",
            ImGuiTabBarFlags_FittingPolicyScroll)) {

        for (std::size_t i = 0;
             i < explorerTabs_.size(); ++i) {

            const auto& selection =
                explorerTabs_[i].selection;

            bool open = true;

            const bool active =
                selection.key == state_.selection.key;

            const bool browse = explorerTabs_[i].kind == DocumentTabKind::Browse;
            const std::string label =
                (browse ? "Browse · " : "") + selection.label + "###" + selection.key;

            ImGuiTabItemFlags tabFlags = active
                ? ImGuiTabItemFlags_SetSelected
                : ImGuiTabItemFlags_None;
            if (const auto name=documentDraftName(selection);name) {
                if (const auto found=documentSaveStates_.find(*name);found!=documentSaveStates_.end() &&
                    found->second.managed && found->second.owned && found->second.dirty)
                    tabFlags |= ImGuiTabItemFlags_UnsavedDocument;
            }

            ImGui::SetNextItemWidth(150.f);

            if (ImGui::BeginTabItem(
                    label.c_str(), &open, tabFlags)) {

                if (ImGui::IsItemClicked() && !active)
                    activateTab = i;

                ImGui::EndTabItem();
            } else if (ImGui::IsItemClicked()) {
                activateTab = i;
            }

            if (browse && ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Double-click to keep this tab. Editing pins it automatically.");
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                    explorerTabs_.open(selection, DocumentTabKind::Pinned);
            }
            if (!open)
                closeTab = i;
        }

        ImGui::EndTabBar();
    }

    ImGui::GetStyle().TabCloseButtonMinWidthSelected =
        previousSelectedCloseWidth;

    ImGui::GetStyle().TabCloseButtonMinWidthUnselected =
        previousUnselectedCloseWidth;

    if (activateTab && !closeTab) {
        detachFollow();
        cancelModelRequest();
        state_.selection = explorerTabs_[*activateTab].selection;
    }

    if (closeTab) {
        const auto closed = explorerTabs_[*closeTab].selection;
        requestDraftClose(closed);
    }

    if (std::exchange(openDraftCloseDialog_, false)) ImGui::OpenPopup("Close asset draft");
    if (ImGui::BeginPopupModal("Close asset draft", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (!pendingDraftClose_) {
            ImGui::CloseCurrentPopup();
        } else {
            const auto pending = *pendingDraftClose_;
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+420.f);
            ImGui::TextUnformatted(pending.name.c_str());
            ImGui::TextWrapped("Keep the working copy for later or abandon it completely? Abandon removes all uncommitted changes, including saved checkpoints. Committed assets and the source cache are unchanged.");
            if (!pending.owned) {
                ImGui::TextWrapped("This draft belongs to another participant. Taking over stops their write authority; it does not abandon the draft.");
                if (ImGui::Button("Take over draft")) {
                    try {
                        if (!authoringHost_ || !authoringHost_->tryAccess([&](auto& workspace) {
                            const auto status = workspace.status();
                            const auto& drafts = status.at("drafts");
                            if (!drafts.contains(pending.name)) throw std::runtime_error("Draft no longer active");
                            const auto& summary = drafts.at(pending.name);
                            if (summary.at("delivered") || summary.at("revision") != pending.revision)
                                throw std::runtime_error("Draft changed; cancel and reopen this review");
                            const auto claim = FollowAuthority::displayed(pending.selection.key, pending.name, summary);
                            const auto result = workspace.run(claim.request(workspace.localEditorSession(),
                                status.at("change").template get<std::uint64_t>()));
                            if (!result.value("ok",false)) throw std::runtime_error(result.value("message","Takeover declined"));
                            pendingDraftClose_->revision = result.at("revision").template get<std::uint64_t>();
                            pendingDraftClose_->owned = true;
                            pendingDraftClose_->collaboratorEdited = result.value("document_collaborator_edited",false);
                        })) throw std::runtime_error("Forge busy; retry taking over");
                        detachFollow();
                        draftCloseError_.clear();
                    } catch (const std::exception& error) { draftCloseError_ = error.what(); }
                }
            }
            if (pending.collaboratorEdited)
                ImGui::TextWrapped("This also abandons changes contributed by another participant.");
            if (const auto state = documentSaveStates_.find(pending.name);
                state == documentSaveStates_.end() || state->second.revision != pending.revision)
                ImGui::TextWrapped("Draft changed since this dialog opened. Cancel and retry to abandon the current revision.");
            const auto current = documentSaveStates_.find(pending.name);
            const bool canAbandon = current != documentSaveStates_.end() &&
                current->second.owned && current->second.revision == pending.revision &&
                !pendingDefinitionTransaction_;
            ImGui::BeginDisabled(!canAbandon);
            if (ImGui::Button("Abandon draft")) {
                if (discardDocument(pending.selection, pending.revision, true)) {
                    closeDocumentTab(pending.selection.key);
                    pendingDraftClose_.reset();
                    ImGui::CloseCurrentPopup();
                } else draftCloseError_ = cacheReloadStatus_;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("Keep draft & close")) {
                closeDocumentTab(pending.selection.key);
                pendingDraftClose_.reset();
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel close")) {
                pendingDraftClose_.reset();
                ImGui::CloseCurrentPopup();
            }
            if (!draftCloseError_.empty()) ImGui::TextWrapped("%s", draftCloseError_.c_str());
            ImGui::PopTextWrapPos();
        }
        ImGui::EndPopup();
    }

    if (state_.selection.key != lastSelectedKey_) {
        synchronizeDocument();
        lastSelectedKey_ = state_.selection.key;
        handleSelectionChanged();
        lastAnimationUpdateMs_ = SDL_GetTicks();
    }

    if (state_.selection.key == ReferencePanel::TabKey) {
        state_.viewportWidth = state_.viewportHeight = 0;
        references_.render(thumbnailRenderer_);
        ImGui::EndChild();
        ImGui::End();
        return;
    }

    // Playtest tabs are transient. The browser history must never resurrect a
    // stopped session, and the play surface occupies the normal tab body.
    if (const auto id = activePlaytestTab()) {
        ImGui::PushID(state_.selection.key.c_str());
        if (renderPlaytest_) renderPlaytest_(*id);
        ImGui::PopID();
        ImGui::EndChild();
        ImGui::End();
        return;
    }

    const auto recordVisit = [&]() {
        // While a model is opening its old selection key can still be present.
        if (state_.selection.key.empty() || followingAgent() || playtestId(state_.selection.key)) return;
        if (!explorerHistory_.empty() && explorerHistory_[explorerHistoryIndex_].key == state_.selection.key) return;
        if (!explorerHistory_.empty()) explorerHistory_.resize(explorerHistoryIndex_+1);
        explorerHistory_.push_back(state_.selection);
        explorerHistoryIndex_ = explorerHistory_.size()-1;
    };
    recordVisit();
    const bool canBack = !explorerHistory_.empty() && explorerHistoryIndex_ > 0;
    const bool canForward = !explorerHistory_.empty() && explorerHistoryIndex_+1 < explorerHistory_.size();
    const auto& io = ImGui::GetIO();
    ImGui::BeginDisabled(!canBack);
    const bool back = ui::iconButton("HistoryBack",ui::Icon::ChevronLeft,"Back (Alt+Left)",ImVec2(24,24));
    ImGui::EndDisabled(); ImGui::SameLine();
    ImGui::BeginDisabled(!canForward);
    const bool forward = ui::iconButton("HistoryForward",ui::Icon::ChevronRight,"Forward (Alt+Right)",ImVec2(24,24));
    ImGui::EndDisabled(); ImGui::SameLine();
    if (canBack && (back || (!io.WantTextInput && io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_LeftArrow,false)))) {
        state_.selection = explorerHistory_[--explorerHistoryIndex_];
    } else if (canForward && (forward || (!io.WantTextInput && io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_RightArrow,false)))) {
        state_.selection = explorerHistory_[++explorerHistoryIndex_];
    }
    if (state_.selection.key != lastSelectedKey_) {
        detachFollow();
        cancelModelRequest();
        explorerTabs_.open(state_.selection, documentDraftName(state_.selection)
            ? DocumentTabKind::Pinned : DocumentTabKind::Browse);
        synchronizeDocument();
        lastSelectedKey_ = state_.selection.key;
        handleSelectionChanged();
        lastAnimationUpdateMs_ = SDL_GetTicks();
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(state_.selection.label.c_str());

    if (presentation()==DocumentPresentation::ModelDraft) {
        setDocumentInspection(false);
        state_.studioWorldCanvas=false;
        state_.compactWorldCanvas=false;
        state_.worldEditor.enabled=false;
        using W=eld::studio::Workspace;
        if (studio_.workspace!=W::Modeling && studio_.workspace!=W::Materials && studio_.workspace!=W::Animation)
            studio_.activate(W::Modeling);
        const char* modes[]={"Geometry","Materials","Animation"};
        int mode=studio_.workspace==W::Materials?1:studio_.workspace==W::Animation?2:0;
        ImGui::SetNextItemWidth(140.f);
        if (ImGui::Combo("##ModelContext",&mode,modes,3))
            studio_.activate(mode==1?W::Materials:mode==2?W::Animation:W::Modeling);
        if (authoringHost_) {
            if (!pendingModel()) modelView_.workspace = studio_.workspace;
            ImGui::PushID(state_.selection.key.c_str());
            renderSharedModelForge(true);
            ImGui::PopID();
        } else ImGui::TextDisabled("Connect Forge to edit models.");
        ImGui::EndChild();
        ImGui::End();
        return;
    }

    if (presentation()==DocumentPresentation::WorldRegion) {
        setDocumentInspection(false);
        studio_.activate(eld::studio::Workspace::World);
        if (ImGui::SmallButton("Inspect native region")) {
            detachFollow();
            editableRegionDocuments_.erase(state_.selection.key);
            setDocumentInspection(true);
            handleSelectionChanged();
        } else {
            focusFollowRegion();
            ImGui::PushID(state_.selection.key.c_str());
            renderWorldDocumentUi();
            ImGui::PopID();
            ImGui::EndChild();
            ImGui::End();
            return;
        }
    }
    setDocumentInspection(true);
    state_.studioWorldCanvas=false;
    state_.compactWorldCanvas=false;
    state_.worldEditor.enabled=false;

    definitionTransientPreview_.reset();
    const auto previousScaleTarget = state_.npcScaleTarget;
    state_.npcScaleTarget.reset();
    state_.npcScaleCanStart = false;
    const auto type = state_.selection.type;

    bool editRegion=false;
    if (type==CacheTreeNodeType::MapRegion && state_.activeMap) {
        ImGui::SameLine();
        editRegion=ui::iconButton("EditWorld",ui::Icon::Geometry,"Edit region",ImVec2(26,24));
    }
    prepareExplorerDefinition();
    prepareAuxiliaryDocument();
    const auto* definition=explorerDefinitionSnapshot();
    if (type==CacheTreeNodeType::Npc && definition && authoringHost_) {
        const auto& npc=std::get<eld::npc::NpcDefinition>(definition->draft());
        const auto binding=sharedDefinitions_.find(state_.selection.key);
        const bool shared=binding!=sharedDefinitions_.end();
        if (!shared || !binding->second.delivered)
            state_.npcScaleTarget=CacheExplorerState::NpcScaleTarget{
                state_.selection.key,shared?binding->second.revision:UINT64_MAX,{npc.scaleX,npc.scaleY}};
        state_.npcScaleCanStart=(!shared || (binding->second.fresh && !binding->second.delivered)) && !pendingDefinitionTransaction_;
    }
    // NPC editing selects the specific reference rather than deduplicating
    // repeated slots. Other families still edit their native model directly.
    std::set<std::uint16_t> geometryModels;
    if (type==CacheTreeNodeType::Model && state_.selection.fileId>=0 && state_.selection.fileId<=65535)
        geometryModels.insert(static_cast<std::uint16_t>(state_.selection.fileId));
    else if (state_.activeModel) for (const auto& face:state_.activeModel->faces)
        if (face.provenance) geometryModels.insert(face.provenance->modelId);
    if (geometryModels.empty()) {
        if (state_.activeNpc)
            geometryModels.insert(state_.activeNpc->modelIds.begin(),state_.activeNpc->modelIds.end());
        if (state_.activeLocation) for (const auto& model:state_.activeLocation->models)
            geometryModels.insert(model.id);
        if (state_.activeItem && state_.activeItem->inventoryModelId)
            geometryModels.insert(*state_.activeItem->inventoryModelId);
        if (state_.activeIdentityKit)
            geometryModels.insert(state_.activeIdentityKit->modelIds.begin(),state_.activeIdentityKit->modelIds.end());
        if (state_.activeSpotAnimation && state_.activeSpotAnimation->definition.modelId)
            geometryModels.insert(*state_.activeSpotAnimation->definition.modelId);
    }
    if (type==CacheTreeNodeType::Item && itemViewMode_!=ItemViewMode::Inventory) {
        // The equipped mannequin contains unrelated body models.
        geometryModels.clear();
        if (state_.activeItem && state_.activeItem->inventoryModelId)
            geometryModels.insert(*state_.activeItem->inventoryModelId);
    }
    const bool npcComponents = type==CacheTreeNodeType::Npc && state_.activeNpc &&
        (!state_.activeNpc->modelIds.empty() || !state_.activeNpc->headModelIds.empty());
    state_.explorerGeometryAvailable=authoringHost_ && (npcComponents || !geometryModels.empty());
    state_.explorerRecolorAvailable=authoringHost_ && definition && state_.activeModel &&
        (type==CacheTreeNodeType::Npc || type==CacheTreeNodeType::Location ||
         (type==CacheTreeNodeType::Item && itemViewMode_==ItemViewMode::Inventory));
    if (!state_.explorerRecolorAvailable) state_.viewerColorPick=false;
    if (!state_.npcScaleTarget || !previousScaleTarget ||
        state_.npcScaleTarget->key != previousScaleTarget->key)
        state_.npcScaleTool = false;
    if (state_.sharedTransformDrag && state_.sharedTransformDrag->npc &&
        state_.npcScaleTarget && state_.sharedTransformDrag->npc->key == state_.npcScaleTarget->key &&
        state_.sharedTransformDrag->npc->revision != state_.npcScaleTarget->revision)
        studioDefinitionStatus_ = "Draft changed during scaling; gesture canceled.";
    if (!state_.npcScaleTarget || state_.npcScaleTarget != previousScaleTarget) {
        state_.npcScalePreview.reset();
        state_.npcPendingScale.reset();
    }
    ImGui::Separator();


    const auto content = ImGui::GetContentRegionAvail();
    const float height = std::max(1.f, content.y);

    constexpr float inspectorRail=24.f;
    const float maximumInspector =
        std::max(1.f, content.x - 160.f - 5.f - inspectorRail - gap * 3.f);

    const float inspectorWidth = std::clamp(
        explorerInspectorWidth_,
        std::min(240.f, maximumInspector),
        maximumInspector);

    const bool inspectorWasOpen=explorerInspectorOpen_;
    const float previewWidth = std::max(
        1.f, inspectorWasOpen ? content.x - inspectorWidth - 5.f - inspectorRail - gap * 3.f : content.x-inspectorRail-gap);

    std::optional<CacheSelection> relationshipNavigation;
    bool referencesVisible=false;
    relationshipsPanel_.clearHover();

    ImGui::PushStyleVar(
        ImGuiStyleVar_WindowPadding,ImVec2(0,0));

    ImGui::BeginChild(
        "##ExplorerVisualWorkspace",
        ImVec2(previewWidth,height),false,
        ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse);

    ImGui::PopStyleVar();

    const bool nativeAsset =
        assetnav::identity(state_.selection).has_value();

    viewportPanel_.explorerHeaderAction = [this]() {
        assetBrowser_.renderCompactAlias(
            state_,assetCatalogPath());
    };

    state_.npcComponentProjectRevision = projectRevision_;
    state_.npcModelLabel = [this](std::uint16_t id) { return npcModelAlias(id); };
    const auto refreshBinaryDraft = [&] {
        refreshAuxiliaryBinary();
        if (editableDefinitionFamily(type) &&
            sharedDefinitions_.contains(state_.selection.key) &&
            studioDefinitionDrafts_.contains(state_.selection.key) &&
            studioDefinitionDrafts_.at(state_.selection.key)) {
            try {
                const auto& snapshot = *studioDefinitionDrafts_.at(state_.selection.key);
                const auto revision = sharedDefinitions_.at(state_.selection.key).previewRevision;
                if (hexInspector_.needsDefinitionDraft(assets_.cache(),state_.selection,revision))
                    hexInspector_.setDefinitionDraft(type,revision,snapshot.nativeEncoding());
            } catch (const std::exception& error) {
                hexInspector_.clearDefinitionDraft();
                ImGui::TextWrapped("Draft encoding unavailable: %s",error.what());
            }
        }
    };

    // Clear the previous document's links before drawing either byte view.
    // A click in the main canvas can also request a currently closed inspector.
    static std::string propertyFocusAsset;

    if (propertyFocusAsset != state_.selection.key) {
        propertyFocusAsset = state_.selection.key;

        ui::PropertyTable::focusedOpcode.reset();
        ui::PropertyTable::requestedRange.reset();
        ui::PropertyTable::scrollToFocusedProperty = false;
        hexInspector_.requestedInspectorOpcode.reset();
    }

    const auto primary = nativeContent(type);
    const bool browser = primary == NativeContent::Browser;
    const bool observedMessage = renderObservedMessage();
    const bool bytesInCanvas = !observedMessage && !browser &&
        ViewportWorkspaceRouter::kindFor(state_) == ViewportViewKind::None;

    if (!observedMessage && (bytesInCanvas || browser)) {
        state_.viewportWidth = state_.viewportHeight = 0;
        // Reuse the same native inspector for files, record-only definitions
        // and failed previews. Each document has independent scroll positions.
        ImGui::PushID(state_.selection.key.c_str());
        if (state_.selection.key.empty()) {
            ImGui::TextWrapped("Choose an asset or cache entry to inspect it.");
        } else if (browser) {
            relationshipNavigation = renderContainer(state_);
        } else {
            if (!state_.assetPreviewError.empty())
                ImGui::TextWrapped("Preview unavailable. %s",state_.assetPreviewError.c_str());
            else if (primary == NativeContent::Visual)
                ImGui::TextWrapped("No decoded preview is available for this entry.");
            if (nativeAsset) {
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted("Native bytes");
                ImGui::SameLine();
                viewportPanel_.explorerHeaderAction();
            }
            refreshBinaryDraft();
            hexInspector_.render(assets_.cache(),state_.selection);
            if (hexInspector_.requestedInspectorOpcode) explorerInspectorOpen_ = true;
        }
        ImGui::PopID();
    } else if (!observedMessage) {
        viewportPanel_.render(state_,previewWidth,height,midiPlayer_,[this]() {
            if (auxiliaryDocuments_.contains(state_.selection.key)) renderAuxiliaryPlayback();
            else renderAnimationControls();
        });
    }

    updateExplorerNpcGizmo();
    if (state_.viewerPickedColor) explorerInspectorOpen_=true;
    viewportPanel_.explorerHeaderAction = {};
    viewportPanel_.explorerCanvasAction = {};
    std::optional<std::uint16_t> geometryTarget;
    if (auto requested=std::exchange(state_.explorerGeometryRequest,std::nullopt)) {
        state_.viewportGizmoMode=*requested;
        if (npcComponents) chooseNpcComponent(false);
        else if (type==CacheTreeNodeType::Model && geometryModels.size()==1) geometryTarget=*geometryModels.begin();
        else if (!geometryModels.empty()) ImGui::OpenPopup("##ChooseGeometry");
    }
    if (ImGui::BeginPopup("##ChooseGeometry")) {
        ImGui::TextUnformatted("Edit component geometry");
        ImGui::TextWrapped("Editing this model changes the preview of every asset that uses it.");
        for (auto id:geometryModels) {
            const auto label="Model #"+std::to_string(id);
            if (ImGui::Selectable(label.c_str())) { geometryTarget=id; ImGui::CloseCurrentPopup(); }
        }
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (editRegion || geometryTarget) {
        if (geometryTarget) {
            requestComponentEditor(*geometryTarget,eld::studio::Workspace::Modeling);
        } else {
            detachFollow();
            pinCurrentDocument();
            editableRegionDocuments_.insert(state_.selection.key);
            studio_.activate(eld::studio::Workspace::World);
        }
        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::End();
        return;
    }


    ImGui::EndChild();

    state_.viewerSelectedFace = -1;
    ui::PropertyTable::hoveredRecolor.reset();
    ui::PropertyTable::hoveredModel.reset();
    state_.npcInspectorHoveredSlot.reset();
    if (inspectorWasOpen) {
        ImGui::SameLine();
        explorerInspectorWidth_ =
            ui::horizontalSplitter(
                    "##inspectionSplitter",
                    inspectorWidth,
                    height,
                    std::min(240.f, maximumInspector),
                    maximumInspector,
                    true);

        ImGui::SameLine();

        // Child scroll positions and selected inspector tabs belong to this document.
        ImGui::PushID(state_.selection.key.c_str());
        ImGui::BeginChild(
            "ExplorerInspection", ImVec2(inspectorWidth, height), true);

        const bool openNativeProperty =
            hexInspector_.requestedInspectorOpcode.has_value();

        if (openNativeProperty) {
            ui::PropertyTable::focusedOpcode =
                hexInspector_.requestedInspectorOpcode;

            ui::PropertyTable::scrollToFocusedProperty = true;

            hexInspector_.requestedInspectorOpcode.reset();
        }

        if (!bytesInCanvas) refreshBinaryDraft();
        if (ImGui::BeginTabBar("ExplorerInspectionTabs")) {
            if (ImGui::BeginTabItem(
                    "Inspector",nullptr,
                    (openNativeProperty || state_.viewerPickedColor || npcReplacement_)
                        ? ImGuiTabItemFlags_SetSelected
                        : ImGuiTabItemFlags_None)) {
                explorerBinaryVisible_ = false;
                if (openNativeProperty) explorerPropertySearch_.fill(0);
                ImGui::SetNextItemWidth(-1.f);
                ImGui::InputTextWithHint("##propertySearch","Filter properties...",explorerPropertySearch_.data(),explorerPropertySearch_.size());
                struct FilterScope {
                    explicit FilterScope(const char* filter) { ui::PropertyTable::filter = filter; }
                    ~FilterScope() { ui::PropertyTable::filter = {}; }
                } propertyFilter(explorerPropertySearch_.data());
                if ((type == CacheTreeNodeType::Npc || type == CacheTreeNodeType::Item) &&
                    state_.selection.definitionId >= 0)
                    renderGameplayInspector();
                const auto size = ImGui::GetContentRegionAvail();
                if (renderAuxiliaryInspector()) {}
                else if (explorerDefinitionSnapshot())
                    renderExplorerDefinitionEditor();
                else {
                    if (editableDefinitionFamily(type) && !studioDefinitionStatus_.empty())
                        ImGui::TextWrapped("%s", studioDefinitionStatus_.c_str());
                    detailsPanel_.render(state_, size.x, size.y);
                }

                // Do not repeatedly force scrolling for unsupported fields.
                ui::PropertyTable::scrollToFocusedProperty = false;
                ImGui::EndTabItem();
            }

            bool locateNativeProperty = false;
            if (ui::PropertyTable::requestedOpcode || ui::PropertyTable::requestedRange)
                refreshBinaryDraft();

            if (auto link=std::exchange(ui::PropertyTable::requestedRange,std::nullopt)) {
                hexInspector_.locateProperty(assets_.cache(),state_.selection,*link);
                locateNativeProperty=true;
            }

            if (ui::PropertyTable::requestedOpcode) {
                ui::PropertyTable::focusedOpcode =
                    ui::PropertyTable::requestedOpcode;
                hexInspector_.locateOpcode(
                    assets_.cache(), state_.selection,
                    *ui::PropertyTable::requestedOpcode);
                locateNativeProperty = true;

                ui::PropertyTable::requestedOpcode.reset();
            }

            if (!bytesInCanvas && type != CacheTreeNodeType::Root && type != CacheTreeNodeType::Index &&
                ImGui::BeginTabItem(
                    "Binary",nullptr,
                    locateNativeProperty
                        ? ImGuiTabItemFlags_SetSelected
                        : ImGuiTabItemFlags_None)) {
                explorerBinaryVisible_ = true;

                refreshBinaryDraft();
                hexInspector_.render(
                    assets_.cache(),state_.selection);

                ImGui::EndTabItem();
            }

            if (state_.activeModel && state_.activeRenderModel) {
                if (ImGui::BeginTabItem("Materials")) {
                    explorerBinaryVisible_=false;
                    if (npcComponents || !geometryModels.empty()) {
                        ImGui::BeginDisabled(!authoringHost_);
                        if (ImGui::Button("Edit textures and UVs",ImVec2(-1,0))) {
                            if (npcComponents) chooseNpcComponent(true);
                            else if (geometryModels.size()==1)
                                requestComponentEditor(*geometryModels.begin(),eld::studio::Workspace::Materials);
                            else ImGui::OpenPopup("##EditComponentMaterials");
                        }
                        if (ImGui::IsItemHovered())
                            ImGui::SetTooltip("%s",npcComponents ? "Choose an NPC slot and who the edit affects."
                                : "Open the shared model draft. Edits affect all linked previews.");
                        if (ImGui::BeginPopup("##EditComponentMaterials")) {
                            ImGui::TextUnformatted("Choose model to edit");
                            ImGui::TextWrapped("Editing a shared model affects every linked preview.");
                            for (const auto id:geometryModels) {
                                if (ImGui::Selectable(("Model #"+std::to_string(id)).c_str())) {
                                    requestComponentEditor(id,eld::studio::Workspace::Materials);
                                    ImGui::CloseCurrentPopup();
                                }
                            }
                            ImGui::EndPopup();
                        }
                        ImGui::EndDisabled();
                    }
                    uvViewPanel_.render(state_);
                    ImGui::EndTabItem();
                }
            }
            if (nativeAsset && ImGui::BeginTabItem("References")) {
                referencesVisible=true;
                explorerBinaryVisible_=false;
                if (ui::iconButton(
                        "HighlightSettings",
                        ui::Icon::Materials,
                        "Highlight settings",
                        ImVec2(26,24))) {
                    ImGui::OpenPopup("##HighlightSettings");
                }

                ImGui::SameLine();
                ImGui::TextUnformatted("Dependencies");

                if (ImGui::BeginPopup("##HighlightSettings")) {

                    ImGui::TextUnformatted("Highlight settings");

                    ImGui::Checkbox(
                        "Enable highlighting",
                        &state_.viewerHighlightEnabled);
                    ImGui::Separator();

                    ImGui::ColorEdit3(
                        "Color",
                        state_.viewerHighlightColor,
                        ImGuiColorEditFlags_NoInputs);

                    ImGui::SliderFloat(
                        "Opacity",
                        &state_.viewerHighlightOpacity,
                        0.f,1.f,"%.2f");

                    if (ImGui::Button("Reset")) {
                        state_.viewerHighlightColor[0] = .15f;
                        state_.viewerHighlightColor[1] = .85f;
                        state_.viewerHighlightColor[2] = 1.f;
                        state_.viewerHighlightOpacity = .20f;
                    }

                    ImGui::EndPopup();
                }

                if (const auto* draft=explorerDefinitionSnapshot(); draft && draft->modified()) {
                    ImGui::TextDisabled("Project references · partial coverage");
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("Indexed references use the current project view. Some reverse links may be absent.");
                }
                relationshipNavigation = relationshipsPanel_.render(
                    projectAssets(),state_,[this](eld::asset::AssetIdentity id,bool hovered) {
                        if (id.kind == eld::asset::AssetKind::Sequence)
                            return animationThumbnail(id.id,hovered);

                        return assetThumbnail(id);
                    },
                    [this](std::uint16_t sequenceId) {
                        if (!animationSource_)
                            return;

                        const auto sequence =
                            projectAnimations().find(sequenceId);

                        if (!sequence || sequence->frames.empty())
                            return;

                        clearNpcActionView();
                        startAnimationView(sequenceId);
                    });

                ImGui::EndTabItem();
            }

            ImGui::EndTabBar();
        }

        ImGui::EndChild();
        ImGui::PopID();
    } else explorerBinaryVisible_=false;

    ImGui::SameLine();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(1,2));
    ImGui::BeginChild("##InspectorRail",ImVec2(inspectorRail,height),true,
        ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    if (ui::iconButton("ToggleInspector",inspectorWasOpen?ui::Icon::ChevronRight:ui::Icon::ChevronLeft,
            inspectorWasOpen?"Collapse inspector":"Open inspector",ImVec2(20,24)))
        explorerInspectorOpen_=!inspectorWasOpen;
    ImGui::EndChild();

    state_.viewerHighlightedFaces.clear();

    if (state_.viewerHighlightEnabled &&
        referencesVisible &&
        state_.activeModel &&
        !relationshipNavigation) {

        if (const auto hovered =
                relationshipsPanel_.hoveredAsset()) {

            using K = eld::asset::AssetKind;
            using Selection = eld::graphics::FaceSelection;

            if (hovered->kind == K::Model) {
                state_.viewerHighlightedFaces =
                    Selection::component(
                        *state_.activeModel,hovered->id);
            } else if (hovered->kind == K::Texture) {
                state_.viewerHighlightedFaces =
                    Selection::texture(
                        *state_.activeModel,hovered->id);
            }
        }
    }

    if (state_.viewerHighlightEnabled && state_.activeModel &&
        !relationshipNavigation && ui::PropertyTable::hoveredModel) {
        state_.viewerHighlightedFaces=eld::graphics::FaceSelection::component(
            *state_.activeModel,*ui::PropertyTable::hoveredModel);
    }

    if (state_.viewerHighlightEnabled &&
        state_.activeModel &&
        !relationshipNavigation &&
        ui::PropertyTable::hoveredRecolor) {

        const auto [from,to] =
            *ui::PropertyTable::hoveredRecolor;

        state_.viewerHighlightedFaces =
            eld::graphics::FaceSelection::recolor(
                *state_.activeModel,from,to);
    }

    if (relationshipNavigation && npcComponents && authoringHost_ &&
        relationshipNavigation->type == CacheTreeNodeType::Model && relationshipNavigation->fileId >= 0 &&
        relationshipNavigation->fileId <= UINT16_MAX) {
        chooseNpcComponent(false,static_cast<std::uint16_t>(relationshipNavigation->fileId));
        if (state_.npcComponentRequest) relationshipNavigation.reset();
    }
    renderNpcComponentDialog();
    if (relationshipNavigation) {
        detachFollow();
        pinCurrentDocument();
        state_.selection = *relationshipNavigation;
        pinCurrentDocument();
    }

    ImGui::EndChild();
    ImGui::End();
}

} // namespace eld::elforge
