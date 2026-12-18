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

    // Application-level navigation.
    ImGui::TextUnformatted("ELDORIA");
    ImGui::SameLine();
    ImGui::TextDisabled(" / Explorer");

    ImGui::SameLine();

    if (ImGui::Button("Studio [F1]")) {
        setExplorerMode(false);
        ImGui::End();
        return;
    }

    ImGui::SameLine();

    if (ui::iconButton(
            "ReloadCache", ui::Icon::Restart,
            "Reload native cache", ImVec2(28, 24))) {
        cacheReloadRequested_ = true;
        hexInspector_.invalidate();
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

    ImGui::TextWrapped(
        "%s", state_.selection.label.c_str());

    const auto type = state_.selection.type;

    const bool editable =
        (type == CacheTreeNodeType::Npc &&
         bool(state_.activeNpc)) ||
        (type == CacheTreeNodeType::Location &&
         bool(state_.activeLocation)) ||
        (type == CacheTreeNodeType::MapRegion &&
         bool(state_.activeMap));

    if (editable) {
        ImGui::SameLine();

        if (ImGui::Button("Open in Studio")) {
            const bool world =
                type == CacheTreeNodeType::MapRegion;

            setExplorerMode(false);

            studio_.activate(
                world
                    ? eld::studio::Workspace::World
                    : eld::studio::Workspace::Assets);

            ImGui::EndChild();
            ImGui::End();
            return;
        }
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

        viewportPanel_.render(
            state_, previewWidth, height,
            midiPlayer_,
            [this]() { renderAnimationControls(); });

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

    if (ImGui::BeginTabBar("InspectionViews")) {
        if (ImGui::BeginTabItem("Binary")) {
            explorerBinaryVisible_ = true;

            hexInspector_.render(
                assets_.cache(),state_.selection);

            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Inspector")) {
            explorerBinaryVisible_ = false;
            const auto size = ImGui::GetContentRegionAvail();
            detailsPanel_.render(state_, size.x, size.y);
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

    ImGui::EndChild();
    ImGui::End();
}

} // namespace eld::elforge
