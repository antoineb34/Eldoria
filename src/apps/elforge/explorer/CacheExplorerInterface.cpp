#include "explorer/CacheExplorer.h"
#include <imgui.h>
#include <algorithm>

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

    bool returnFromExplorer = false;

    ImGui::TextUnformatted("CACHE EXPLORER");
    ImGui::SameLine();
    ImGui::TextDisabled("F1 - Return to Studio");

    if (ImGui::Button("Reload cache")) {
        cacheReloadRequested_ = true;
        hexInspector_.invalidate();
    }

    ImGui::SameLine();

    if (ImGui::Button("Edit in Studio")) {
        setExplorerMode(false);

        studio_.activate(
            state_.activeMap
                ? eld::studio::Workspace::World
                : eld::studio::Workspace::Assets);

        returnFromExplorer = true;
    }

    ImGui::SameLine();
    ImGui::TextDisabled("Read-only cache inspection");

    ImGui::SameLine();
    if (ImGui::Button(
            explorerCatalogView_ ? "Raw cache" : "Asset catalog"))
        explorerCatalogView_ = !explorerCatalogView_;


    if (returnFromExplorer) {
        ImGui::End();
        return;
    }


    if (ImGui::RadioButton("Preview", !explorerHexView_))
        explorerHexView_ = false;

    ImGui::SameLine();

    if (ImGui::RadioButton("Hex / Binary", explorerHexView_))
        explorerHexView_ = true;

    ImGui::Separator();


    state_.studioWorldCanvas = false;
    state_.compactWorldCanvas = false;
    state_.worldEditor.enabled = false;

    const auto available = ImGui::GetContentRegionAvail();
    const float gap = ImGui::GetStyle().ItemSpacing.x;

    const float treeWidth =
        std::clamp(available.x * .24f, 150.f, 320.f);

    const float detailsWidth =
        available.x >= 850.f
            ? std::clamp(available.x * .24f, 200.f, 340.f)
            : 0.f;

    const float canvasWidth = std::max(
        100.f, available.x - treeWidth - gap -
        (detailsWidth > 0 ? detailsWidth + gap : 0.f));

    if (explorerCatalogView_)
        assetBrowser_.render(
            state_, assetCatalogPath(),
            treeWidth, available.y);
    else
        treePanel_.render(
            state_, treeWidth, available.y);

    ImGui::SameLine();

    if (explorerHexView_) {
        ImGui::BeginChild(
            "NativeBinaryInspector",
            ImVec2(canvasWidth, available.y));

        hexInspector_.render(
            assets_.cache(), state_.selection);

        ImGui::EndChild();
    } else {
    viewportPanel_.render(
        state_, canvasWidth, available.y,
        midiPlayer_,
        [this]() { renderAnimationControls(); });
    }

    if (detailsWidth > 0) {
        ImGui::SameLine();
        detailsPanel_.render(
            state_, detailsWidth, available.y);
    }

    ImGui::End();

}

}
