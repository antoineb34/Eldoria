#include "ui/PropertyTable.h"
#include "graphics/appearance/FaceSelection.h"
#include "explorer/CacheExplorer.h"

#include <imgui.h>
#include "ui/IconButton.h"
#include "ui/SplitPane.h"
#include <algorithm>
#include <optional>
#include <utility>

namespace eld::elforge {

void CacheExplorer::renderCacheExplorerUi() {
    auto* viewport = ImGui::GetMainViewport();

    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);

    constexpr auto flags =
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse;

    ImGui::Begin("Cache Explorer", nullptr, flags);

    if (ui::iconButton(
            "ReloadCache", ui::Icon::Restart,
            "Reload native cache", ImVec2(28, 24))) {
        cacheReloadRequested_ = true;
        hexInspector_.invalidate();
        relationshipsPanel_.invalidate();
    }

    ImGui::SameLine();
    ImGui::TextDisabled("Read-only native cache");

    if (!cacheReloadStatus_.empty())
        ImGui::TextDisabled(
            "%s", cacheReloadStatus_.c_str());

    ImGui::Separator();

    state_.studioWorldCanvas = false;
    state_.compactWorldCanvas = false;
    state_.worldEditor.enabled = false;

    const auto available =
        ImGui::GetContentRegionAvail();

    const float gap =
        ImGui::GetStyle().ItemSpacing.x;

    const float navigationWidth = std::clamp(
        explorerNavigationWidth_,
        100.f,
        std::max(100.f, available.x * 0.45f));

    // Navigation: semantic assets or physical cache.
    ImGui::BeginChild(
        "ExplorerNavigation",
        ImVec2(navigationWidth, available.y),
        true);

    ImGui::TextUnformatted("BROWSE");

    if (ImGui::RadioButton(
            "Assets", explorerCatalogView_))
        explorerCatalogView_ = true;

    ImGui::SameLine();

    if (ImGui::RadioButton(
            "Cache", !explorerCatalogView_))
        explorerCatalogView_ = false;

    ImGui::Separator();

    const auto navigationSpace =
        ImGui::GetContentRegionAvail();

    if (explorerCatalogView_)
        assetBrowser_.render(
            state_, assetCatalogPath(),
            navigationSpace.x, navigationSpace.y);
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

            const std::string label =
                selection.label + "###" + selection.key;

            const auto tabFlags = active
                ? ImGuiTabItemFlags_SetSelected
                : ImGuiTabItemFlags_None;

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

    if (closeTab) {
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
        lastSelectedKey_ = state_.selection.key;
        handleSelectionChanged();
        lastAnimationUpdateMs_ = SDL_GetTicks();
    }
    ImGui::TextWrapped(
        "%s", state_.selection.label.c_str());

    const auto type = state_.selection.type;

    const bool editable =
        (type == CacheTreeNodeType::Model && state_.selection.fileId >= 0 && state_.selection.fileId <= 65535) ||
        (type == CacheTreeNodeType::Npc &&
         bool(state_.activeNpc)) ||
        (type == CacheTreeNodeType::Location &&
         bool(state_.activeLocation)) ||
        (type == CacheTreeNodeType::MapRegion &&
         bool(state_.activeMap));

    if (type == CacheTreeNodeType::Npc && explorerNpcEditKey_ == state_.selection.key) {
        try {
            syncStudioDefinition({eld::forge::DefinitionFamily::Npc,
                static_cast<std::uint16_t>(state_.selection.definitionId), {}}, false);
        } catch (const std::exception& e) { studioDefinitionStatus_ = e.what(); }
    }
    ImGui::Separator();


    const auto content = ImGui::GetContentRegionAvail();
    const float height = std::max(1.f, content.y);

    const float maximumInspector =
        std::max(1.f, content.x - 160.f - 5.f - gap * 2.f);

    const float inspectorWidth = std::clamp(
        explorerInspectorWidth_,
        std::min(240.f, maximumInspector),
        maximumInspector);

    const float previewWidth = std::max(
        1.f, content.x - inspectorWidth - 5.f - gap * 2.f);

    std::optional<CacheSelection> relationshipNavigation;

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

    bool openStudio = false;
    if (editable) viewportPanel_.explorerCanvasAction = [&openStudio, this](ImVec2 origin, ImVec2 size) {
        if (size.x < 60.f || size.y < 60.f) return;
        const ImVec2 saved = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(ImVec2(origin.x+12.f, origin.y+size.y-50.f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,12.f);
        ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(.17f,.39f,.34f,1.f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered,ImVec4(.25f,.55f,.47f,1.f));
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        openStudio = ImGui::Button("##FloatingStudioEdit",ImVec2(38,38));
        auto* draw = ImGui::GetWindowDrawList();
        const ImU32 ink = IM_COL32(235,250,245,255);
        const ImVec2 pts[] = {{pos.x+9,pos.y+25},{pos.x+23,pos.y+10},{pos.x+28,pos.y+15},{pos.x+14,pos.y+30},{pos.x+8,pos.y+31}};
        for(int i=0;i<5;++i) draw->AddLine(pts[i],pts[(i+1)%5],ink,2.f);
        draw->AddLine(ImVec2(pos.x+20,pos.y+13),ImVec2(pos.x+25,pos.y+18),ink,2.f);
        if(ImGui::IsItemHovered()) ImGui::SetTooltip(explorerNpcEditKey_ == state_.selection.key ? "Return to original inspection" : "Edit asset");
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar();
        ImGui::SetCursorScreenPos(saved);
    };
    viewportPanel_.render(
        state_,previewWidth,height,
        midiPlayer_,
        [this]() { renderAnimationControls(); });

    viewportPanel_.explorerHeaderAction = {};
    viewportPanel_.explorerCanvasAction = {};
        if (openStudio && type == CacheTreeNodeType::Npc) {
            try {
                if (explorerNpcEditKey_ == state_.selection.key) {
                    explorerNpcEditKey_.clear();
                    handleSelectionChanged();
                } else if (!authoringHost_) {
                    studioDefinitionStatus_ = "Start Forge authoring to edit NPCs";
                } else if (syncStudioDefinition({eld::forge::DefinitionFamily::Npc,
                    static_cast<std::uint16_t>(state_.selection.definitionId), {}}, true)) {
                    explorerNpcEditKey_ = state_.selection.key;
                    previewStudioDefinition();
                }
            } catch (const std::exception& e) { studioDefinitionStatus_ = e.what(); }
            openStudio = false;
        }
        if (openStudio) {
            const bool world = type == CacheTreeNodeType::MapRegion;
            setExplorerMode(false);
            if (type == CacheTreeNodeType::Model) {
                studioRequestedNativeModel_ = static_cast<std::uint16_t>(state_.selection.fileId);
                studio_.activate(eld::studio::Workspace::Modeling);
            } else studio_.activate(world ? eld::studio::Workspace::World : eld::studio::Workspace::Assets);
            ImGui::EndChild(); // visual workspace
            ImGui::EndChild(); // document workspace
            ImGui::End();
            return;
        }


    // Overlay positions are based on the actual render canvas,
    // not the inspector or the surrounding workspace.
    const float canvasX = float(state_.viewportX);
    const float canvasY = float(state_.viewportY);
    const float canvasW = float(state_.viewportWidth);
    const float canvasH = float(state_.viewportHeight);

    if (nativeAsset && canvasW > 180.f && canvasH > 140.f) {
        constexpr float margin = 0.f;
        constexpr float handleWidth = 6.f;
        constexpr float closedWidth = 14.f;

        const float outerRight = canvasX + canvasW - margin;
        const float right = outerRight;

        const float top = canvasY + 42.f;

        const float drawerHeight =
            std::max(60.f,canvasH-50.f-margin);

        const float maxWidth =
            std::max(100.f,canvasW*.65f);

        const float drawerWidth = explorerRelationshipsOpen_
            ? std::clamp(explorerRelationshipsWidth_,
                         100.f,maxWidth)
            : closedWidth;

        const ImVec2 drawerPosition{
            right-drawerWidth,top
        };

        // Left edge is the resize handle.
        // Moving it left increases width; right edge stays fixed.
        if (explorerRelationshipsOpen_) {
            ImGui::SetCursorScreenPos(ImVec2(
                drawerPosition.x-handleWidth,top));

            ImGui::InvisibleButton(
                "##RelationshipWidthHandle",
                ImVec2(handleWidth,drawerHeight));

            if (ImGui::IsItemHovered() ||
                ImGui::IsItemActive()) {

                ImGui::SetMouseCursor(
                    ImGuiMouseCursor_ResizeEW);

                ImGui::GetWindowDrawList()->AddLine(
                    ImVec2(drawerPosition.x-2.f,top),
                    ImVec2(drawerPosition.x-2.f,
                           top+drawerHeight),
                    ImGui::GetColorU32(ImGuiCol_SeparatorActive),
                    2.f);

                if (ImGui::IsItemActive()) {
                    explorerRelationshipsWidth_ =
                        std::clamp(
                            drawerWidth -
                                ImGui::GetIO().MouseDelta.x,
                            100.f,maxWidth);
                }
            }
        }

        if (explorerRelationshipsOpen_) {
        ImGui::SetCursorScreenPos(drawerPosition);

        ImGui::PushStyleVar(
            ImGuiStyleVar_WindowPadding,ImVec2(4,4));

        ImGui::PushStyleVar(
            ImGuiStyleVar_ChildRounding,0.f);

        ImGui::PushStyleColor(
            ImGuiCol_ChildBg,ImVec4(.12f,.13f,.15f,.97f));

        ImGui::BeginChild(
            "##RelatedAssetsDrawer",
            ImVec2(drawerWidth,
                explorerRelationshipsOpen_
                    ? drawerHeight : 34.f),
            true,
            ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_NoScrollWithMouse);

        if (ui::iconButton(
                "HighlightSettings",
                ui::Icon::Materials,
                "Highlight settings",
                ImVec2(26,24))) {
            ImGui::OpenPopup("##HighlightSettings");
        }

        ImGui::SameLine();
        ImGui::TextDisabled("Highlight");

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
        ImGui::EndChild();

        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
        }
        ImGui::SetCursorScreenPos(ImVec2(
            outerRight-closedWidth, top+(drawerHeight-48.f)*.5f));

        ImGui::PushStyleVar(
            ImGuiStyleVar_WindowPadding, ImVec2(0,0));

        ImGui::PushStyleVar(
            ImGuiStyleVar_ChildRounding, 4.f);

        ImGui::PushStyleColor(
            ImGuiCol_ChildBg, ImVec4(.19f,.20f,.22f,1.f));

        ImGui::BeginChild(
            "##RelationshipToggle",
            ImVec2(14,48),false,
            ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_NoScrollWithMouse);

        if (ui::iconButton(
                "ToggleRelatedAssets",
                explorerRelationshipsOpen_
                    ? ui::Icon::ChevronRight
                    : ui::Icon::ChevronLeft,
                "Relationships", ImVec2(14,48)))
            explorerRelationshipsOpen_ =
                !explorerRelationshipsOpen_;



        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
    }


    ImGui::EndChild();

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
        "ExplorerInspection", ImVec2(0, height), true);

    state_.viewerSelectedFace = -1;



    ui::PropertyTable::hoveredRecolor.reset();

    static std::string propertyFocusAsset;

    if (propertyFocusAsset != state_.selection.key) {
        propertyFocusAsset = state_.selection.key;

        ui::PropertyTable::focusedOpcode.reset();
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

    if (ImGui::BeginTabBar("ExplorerInspectionTabs")) {
        if (ImGui::BeginTabItem(
                "Inspector",nullptr,
                openNativeProperty
                    ? ImGuiTabItemFlags_SetSelected
                    : ImGuiTabItemFlags_None)) {
            explorerBinaryVisible_ = false;
            const auto size = ImGui::GetContentRegionAvail();
            if (type == CacheTreeNodeType::Npc && explorerNpcEditKey_ == state_.selection.key)
                renderExplorerNpcEditor();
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

        if (ui::PropertyTable::requestedOpcode) {
            ui::PropertyTable::focusedOpcode =
                ui::PropertyTable::requestedOpcode;
            locateNativeProperty =
                hexInspector_.locateOpcode(
                    assets_.cache(),
                    state_.selection,
                    *ui::PropertyTable::requestedOpcode);

            ui::PropertyTable::requestedOpcode.reset();
        }

        if (ImGui::BeginTabItem(
                "Binary",nullptr,
                locateNativeProperty
                    ? ImGuiTabItemFlags_SetSelected
                    : ImGuiTabItemFlags_None)) {
            explorerBinaryVisible_ = true;

            hexInspector_.render(
                assets_.cache(),state_.selection);

            ImGui::EndTabItem();
        }

        if (state_.activeModel && state_.activeRenderModel) {
            if (ImGui::BeginTabItem("UV")) {
                uvViewPanel_.render(state_);
                ImGui::EndTabItem();
            }
        }

        ImGui::EndTabBar();
    }

    ImGui::EndChild();

    state_.viewerHighlightedFaces.clear();

    if (state_.viewerHighlightEnabled &&
        explorerRelationshipsOpen_ &&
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
