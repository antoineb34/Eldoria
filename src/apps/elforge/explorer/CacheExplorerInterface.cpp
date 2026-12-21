#include "ui/PropertyTable.h"
#include "editor/DocumentPresentation.h"
#include "authoring/definition/DefinitionProperties.h"
#include <set>
#include "graphics/appearance/FaceSelection.h"
#include "explorer/CacheExplorer.h"
#include "live/LiveWorkspace.h"
#include <nlohmann/json.hpp>

#include <imgui.h>
#include "ui/IconButton.h"
#include "ui/SplitPane.h"
#include <algorithm>
#include <optional>
#include <utility>

namespace eld::elforge {

std::optional<std::string> CacheExplorer::documentDraftName(const CacheSelection& selection) const {
    if (isModelDraft(selection)) return selection.key.substr(ModelDraftPrefix.size());
    if (const auto it=sharedDefinitions_.find(selection.key);it!=sharedDefinitions_.end())
        return it->second.name;
    return std::nullopt;
}

const char* CacheExplorer::documentDraftStatus(const std::string& name) const {
    const auto it=documentSaveStates_.find(name);
    if (it==documentSaveStates_.end()) return "Working draft";
    if (!it->second.managed) return "Shared live draft";
    if (it->second.dirty) return "Unsaved changes";
    return "Saved draft";
}

void CacheExplorer::refreshDocumentSaveStates() {
    if (!authoringHost_) return;
    try {
        authoringHost_->tryAccess([&](auto& workspace) {
            const auto status=workspace.status();
            std::map<std::string,DocumentSaveState> next;
            const auto owner=status.at("world_builder");
            for (const auto& [name,summary]:status.at("drafts").items())
                next.emplace(name,DocumentSaveState{summary.value("document_managed",false),
                    summary.value("document_dirty",false),summary.value("document_collaborator_edited",false),
                    summary.at("owner")==owner});
            documentSaveStates_.swap(next);
        });
    } catch (const std::exception& error) { cacheReloadStatus_=error.what(); }
}

void CacheExplorer::saveCurrentDocument() {
    const auto name=documentDraftName(state_.selection);
    if (!name || !authoringHost_) {
        if (!authoringHost_) saveStudioAssetDrafts();
        else studioDefinitionStatus_="No editable asset document selected";
        return;
    }
    if (pendingDefinitionTransaction_ && pendingDefinitionTransaction_->key==state_.selection.key)
        flushDefinitionTransaction(true);
    std::uint64_t revision=state_.studioModelRevision;
    if (!isModelDraft(state_.selection)) {
        const auto& view=sharedDefinitions_.at(state_.selection.key);
        if (!view.fresh) throw std::runtime_error("Wait for the latest definition revision before saving");
        revision=view.revision;
    }
    if (!authoringHost_->tryAccess([&](auto& workspace) {
        const auto status=workspace.status();
        const auto& draft=status.at("drafts").at(*name);
        if (draft.value("delivered",false)) return;
        const auto result=workspace.run({{"op","save_document"},{"session",workspace.localEditorSession()},
            {"draft",*name},{"revision",revision},{"id","save-document-"+std::to_string(status.at("change").template get<std::uint64_t>())}});
        if (!result.value("ok",false))
            throw std::runtime_error(result.value("message","Save rejected"));
        documentSaveStates_[*name]={true,false,false,true};
    })) throw std::runtime_error("Forge busy; retry saving");
    studioDefinitionStatus_=modelForgeStatus_="Document saved";
}

bool CacheExplorer::discardClosingDocument(const CacheSelection& selection) {
    const auto name=documentDraftName(selection);
    if (!name || !authoringHost_) return true;
    // This queued edit has not reached Forge, so never submit it after Close.
    if (pendingDefinitionTransaction_ && pendingDefinitionTransaction_->key==selection.key)
        pendingDefinitionTransaction_.reset();
    bool removed=false, discarded=false;
    try {
        if (!authoringHost_->tryAccess([&](auto& workspace) {
            const auto status=workspace.status();
            if (!status.at("drafts").contains(*name)) { removed=true; return; }
            const auto& summary=status.at("drafts").at(*name);
            if (summary.value("delivered",false) || !summary.value("document_managed",false) ||
                !summary.value("document_dirty",false)) return;
            if (summary.at("owner")!=status.at("world_builder")) return;
            const auto revision=summary.at("revision").template get<std::uint64_t>();
            const auto result=workspace.run({{"op","discard_document"},{"session",workspace.localEditorSession()},
                {"draft",*name},{"revision",revision},{"id","discard-document-"+std::to_string(status.at("change").template get<std::uint64_t>())}});
            if (!result.value("ok",false)) throw std::runtime_error(result.value("message","Close rejected"));
            removed=result.value("removed",false);
            discarded=true;
        })) throw std::runtime_error("Forge busy; retry closing this tab");
    } catch (const std::exception& error) {
        // Keep the tab open if a collaborator or revision prevents discard.
        cacheReloadStatus_=studioDefinitionStatus_=modelForgeStatus_=error.what();
        return false;
    }
    if (removed || discarded) {
        documentSaveStates_.erase(*name);
        if (sharedModelName_==*name) {
            sharedModelName_.clear();
            sharedModelPreviewRevision_=UINT64_MAX;
            state_.studioElements.clear();
            state_.studioPendingMove.reset();
            state_.sharedTransformDrag.reset();
        }
        studioDefinitionDrafts_.erase(selection.key);
        if (removed) {
            sharedDefinitions_.erase(selection.key);
            std::erase_if(studioCreatedAssets_,[&](const auto& asset){return asset.key==selection.key;});
            if (newDefinitionModelPrompt_==selection.key) newDefinitionModelPrompt_.reset();
            // Synthetic documents no longer have a backing draft.
            if (isModelDraft(selection) || selection.key.starts_with("studio/draft/")) {
                std::erase_if(explorerHistory_,[&](const auto& asset){return asset.key==selection.key;});
                explorerHistoryIndex_=explorerHistory_.empty()?0:
                    std::min(explorerHistoryIndex_,explorerHistory_.size()-1);
            }
        } else if (const auto it=sharedDefinitions_.find(selection.key);it!=sharedDefinitions_.end()) {
            it->second.fresh=false;
            it->second.previewRevision=UINT64_MAX;
        }
        hexInspector_.invalidate();
        cacheReloadStatus_="Unsaved changes discarded";
    }
    return true;
}

void CacheExplorer::renderCacheExplorerUi() {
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

    bool createModel=false;
    std::optional<eld::forge::PrimitiveKind> createPrimitive;
    ImGui::BeginDisabled(!authoringHost_);
    if (ImGui::Button("New…",ImVec2(0,24))) ImGui::OpenPopup("##CreateDocument");
    if (ImGui::BeginPopup("##CreateDocument")) {
        using P=eld::forge::PrimitiveKind;
        if (ImGui::MenuItem("Empty model")) createModel=true;
        if (ImGui::BeginMenu("Primitive")) {
            for (const auto& [label,kind]:std::initializer_list<std::pair<const char*,P>>{
                {"Cube",P::Cube},{"Plane",P::Plane},{"Sphere",P::Sphere},
                {"Cylinder",P::Cylinder},{"Cone",P::Cone},{"Torus",P::Torus}})
                if (ImGui::MenuItem(label)) { createModel=true; createPrimitive=kind; }
            ImGui::EndMenu();
        }
        ImGui::Separator();
        try {
            if (ImGui::MenuItem("NPC")) createStudioAsset(eld::forge::DefinitionFamily::Npc);
            if (ImGui::MenuItem("Location / scenery")) createStudioAsset(eld::forge::DefinitionFamily::Location);
            const auto type=state_.selection.type;
            const auto id=state_.selection.definitionId;
            const bool duplicable=id>=0 && id<=65535 &&
                (type==CacheTreeNodeType::Npc || type==CacheTreeNodeType::Location);
            if (ImGui::MenuItem("Duplicate selected definition",nullptr,false,duplicable))
                createStudioAsset(type==CacheTreeNodeType::Npc?eld::forge::DefinitionFamily::Npc:eld::forge::DefinitionFamily::Location,
                    static_cast<std::uint16_t>(id));
        } catch (const std::exception& error) { studioDefinitionStatus_=error.what(); }
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Drafts",ImVec2(0,24))) ImGui::OpenPopup("##SharedDrafts");
    if (ImGui::BeginPopup("##SharedDrafts")) {
        renderSharedDraftMenu();
        ImGui::EndPopup();
    }
    ImGui::EndDisabled();
    renderStudioProjectMenu();
    ImGui::SameLine();
    if (ImGui::Button("Tools")) ImGui::OpenPopup("##SpecializedTools");
    if (ImGui::BeginPopup("##SpecializedTools")) {
        if (ImGui::MenuItem("Image authoring")) imageForgeOpen_=true;
        if (ImGui::MenuItem("Frame / animation authoring")) animationForgeOpen_=true;
        if (ImGui::MenuItem("Definition recipes")) definitionForgeOpen_=true;
        ImGui::EndPopup();
    }
    if (createModel) {
        studio_.activate(eld::studio::Workspace::Modeling);
        studioRequestedNativeModel_.reset();
        studioRequestedModelDraft_.reset();
        studioNewModelRequested_=true;
        studioRequestedPrimitive_=createPrimitive;
        state_.viewportGizmoMode=ViewportGizmoMode::Move;
    }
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

        if (explorerCatalogView_)
            assetBrowser_.render(
                state_, assetCatalogPath(),
                navigationSpace.x, navigationSpace.y, true);
        else
            treePanel_.render(
                state_,
                navigationSpace.x, navigationSpace.y);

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

    // Keep lightweight asset identities, not duplicate renderers.
    if (!state_.selection.key.empty()) {
        const auto found = std::find_if(
            explorerTabs_.begin(), explorerTabs_.end(),
            [&](const ExplorerTab& tab) {
                return tab.selection.key ==
                       state_.selection.key;
            });

        if (found == explorerTabs_.end())
            explorerTabs_.push_back({state_.selection});
    }

    const auto pendingModel = [&] {
        return studioNewModelRequested_ || studioRequestedNativeModel_.has_value() ||
            studioRequestedModelDraft_.has_value();
    };
    const auto presentation = [&] {
        return documentPresentation(state_.selection,pendingModel(),
            editableRegionDocuments_.contains(state_.selection.key));
    };
    const auto synchronizeDocument = [&] {
        const auto document=presentation();
        setDocumentInspection(document==DocumentPresentation::Native);
        if (document==DocumentPresentation::ModelDraft && isModelDraft(state_.selection) &&
            !pendingModel() && state_.selection.key!="forge/shared-model/"+sharedModelName_) {
            studio_.activate(eld::studio::Workspace::Modeling);
            studioRequestedModelDraft_=state_.selection.key.substr(ModelDraftPrefix.size());
        }
        if (document==DocumentPresentation::WorldRegion)
            studio_.activate(eld::studio::Workspace::World);
    };
    synchronizeDocument();

    // Resolve navigation before rendering asset content.
    if (state_.selection.key != lastSelectedKey_) {
        synchronizeDocument();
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

            const std::string label =
                selection.label + "###" + selection.key;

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

            if (!open)
                closeTab = i;
        }

        ImGui::EndTabBar();
    }

    ImGui::GetStyle().TabCloseButtonMinWidthSelected =
        previousSelectedCloseWidth;

    ImGui::GetStyle().TabCloseButtonMinWidthUnselected =
        previousUnselectedCloseWidth;

    if (activateTab)
        state_.selection =
            explorerTabs_[*activateTab].selection;

    if (closeTab && discardClosingDocument(explorerTabs_[*closeTab].selection)) {
        const auto index = *closeTab;

        const bool closingActive =
            explorerTabs_[index].selection.key ==
            state_.selection.key;

        explorerTabs_.erase(
            explorerTabs_.begin() + index);

        if (closingActive) {
            if (explorerTabs_.empty())
                state_.selection = CacheSelection{};
            else
                state_.selection =
                    explorerTabs_[std::min(
                        index,
                        explorerTabs_.size() - 1)].selection;
        }
    }

    if (state_.selection.key != lastSelectedKey_) {
        synchronizeDocument();
        lastSelectedKey_ = state_.selection.key;
        handleSelectionChanged();
        lastAnimationUpdateMs_ = SDL_GetTicks();
    }

    const auto recordVisit = [&]() {
        if (state_.selection.key.empty()) return;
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
        if (authoringHost_) renderSharedModelForge(true);
        else ImGui::TextDisabled("Connect Forge to edit models.");
        ImGui::EndChild();
        ImGui::End();
        return;
    }

    if (presentation()==DocumentPresentation::WorldRegion) {
        setDocumentInspection(false);
        studio_.activate(eld::studio::Workspace::World);
        if (ImGui::SmallButton("Inspect native region")) {
            editableRegionDocuments_.erase(state_.selection.key);
            setDocumentInspection(true);
            handleSelectionChanged();
        } else {
            renderWorldDocumentUi();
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
    // Component geometry is shared by every referencing definition, unlike
    // per-NPC scale. Route geometry tools through the real model document.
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
    state_.explorerGeometryAvailable=authoringHost_ && !geometryModels.empty();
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

    viewportPanel_.render(
        state_,previewWidth,height,
        midiPlayer_,
        [this]() { renderAnimationControls(); });

    updateExplorerNpcGizmo();
    if (state_.viewerPickedColor) explorerInspectorOpen_=true;
    viewportPanel_.explorerHeaderAction = {};
    viewportPanel_.explorerCanvasAction = {};
    std::optional<std::uint16_t> geometryTarget;
    if (auto requested=std::exchange(state_.explorerGeometryRequest,std::nullopt)) {
        state_.viewportGizmoMode=*requested;
        if (type==CacheTreeNodeType::Model && geometryModels.size()==1) geometryTarget=*geometryModels.begin();
        else if (!geometryModels.empty()) ImGui::OpenPopup("##ChooseGeometry");
    }
    if (ImGui::BeginPopup("##ChooseGeometry")) {
        ImGui::TextUnformatted("Edit component geometry");
        ImGui::TextWrapped("Publishing a change to a shared model affects all assets that use it.");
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

        ImGui::BeginChild(
            "ExplorerInspection", ImVec2(inspectorWidth, height), true);

        static std::string propertyFocusAsset;

        if (propertyFocusAsset != state_.selection.key) {
            propertyFocusAsset = state_.selection.key;

            ui::PropertyTable::focusedOpcode.reset();
            ui::PropertyTable::requestedRange.reset();
            ui::PropertyTable::scrollToFocusedProperty = false;
            hexInspector_.requestedInspectorOpcode.reset();
        }

        const bool openNativeProperty =
            hexInspector_.requestedInspectorOpcode.has_value();

        if (openNativeProperty) {
            ui::PropertyTable::focusedOpcode =
                hexInspector_.requestedInspectorOpcode;

            ui::PropertyTable::scrollToFocusedProperty = true;

            hexInspector_.requestedInspectorOpcode.reset();
        }

        const auto refreshBinaryDraft = [&] {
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

        refreshBinaryDraft();
        if (ImGui::BeginTabBar("ExplorerInspectionTabs")) {
            if (ImGui::BeginTabItem(
                    "Inspector",nullptr,
                    (openNativeProperty || state_.viewerPickedColor)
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
                const auto size = ImGui::GetContentRegionAvail();
                if (explorerDefinitionSnapshot())
                    renderExplorerDefinitionEditor();
                else {
                    if (type == CacheTreeNodeType::Npc && !studioDefinitionStatus_.empty())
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

            if (ImGui::BeginTabItem(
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
                    if (!geometryModels.empty()) {
                        ImGui::BeginDisabled(!authoringHost_);
                        if (ImGui::Button("Edit textures and UVs",ImVec2(-1,0))) {
                            if (geometryModels.size()==1)
                                requestComponentEditor(*geometryModels.begin(),eld::studio::Workspace::Materials);
                            else ImGui::OpenPopup("##EditComponentMaterials");
                        }
                        if (ImGui::IsItemHovered())
                            ImGui::SetTooltip("Open the shared model draft. Publishing changes affects all assets that use it.");
                        if (ImGui::BeginPopup("##EditComponentMaterials")) {
                            ImGui::TextUnformatted("Choose model to edit");
                            ImGui::TextWrapped("Publishing a shared model affects every asset using it.");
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
                    ImGui::TextDisabled("Native references");
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("References reflect the native cache, not unpublished definition changes.");
                }
                relationshipNavigation = relationshipsPanel_.render(
                    assets_,state_,[this](eld::asset::AssetIdentity id,bool hovered) {
                        if (id.kind == eld::asset::AssetKind::Sequence)
                            return animationThumbnail(id.id,hovered);

                        return assetThumbnail(id);
                    },
                    [this](std::uint16_t sequenceId) {
                        if (!animationSource_)
                            return;

                        const auto sequence =
                            animationLibrary_.find(sequenceId);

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

    if (relationshipNavigation)
        state_.selection = *relationshipNavigation;

    ImGui::EndChild();
    ImGui::End();
}

} // namespace eld::elforge
