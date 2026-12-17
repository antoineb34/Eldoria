
#include "studio/StudioToolbar.h"
#include <imgui.h>

namespace eld::studio {

namespace {

bool tab(const char* label, bool active) {
    if (active) {
        ImGui::PushStyleColor(
            ImGuiCol_Button, ImVec4(.22f,.38f,.31f,1));
    }

    const bool clicked = ImGui::Button(label);

    if (active)
        ImGui::PopStyleColor();

    return clicked;
}

}

ToolbarActions renderStudioToolbar(EditorSession& session) {
    ToolbarActions actions;

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("ELFORGE");
    ImGui::SameLine(0, 24);

    const auto workspace = [&](const char* label, Workspace value) {
        if (tab(label, session.workspace == value))
            session.activate(value);
        ImGui::SameLine();
    };

    workspace("World", Workspace::World);
    workspace("Assets", Workspace::Assets);
    workspace("Gameplay", Workspace::Gameplay);
    workspace("Agents", Workspace::Agents);

    ImGui::PushStyleColor(
        ImGuiCol_Button, ImVec4(.20f,.42f,.29f,1));
    actions.play = ImGui::Button("Play");
    ImGui::PopStyleColor();

    if (session.workspace != Workspace::World)
        return actions;

    ImGui::Separator();

    const bool shortcuts =
        !ImGui::GetIO().WantTextInput &&
        !ImGui::IsAnyItemActive() &&
        !ImGui::GetIO().KeyCtrl &&
        !ImGui::GetIO().KeyAlt;

    const auto tool = [&](const char* label,
                          Tool value,
                          ImGuiKey key,
                          const char* hint) {
        if (tab(label, session.tool == value) ||
            (shortcuts && ImGui::IsKeyPressed(key, false)))
            session.activate(value);

        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", hint);

        ImGui::SameLine();
    };

    tool("Select", Tool::Select, ImGuiKey_Q,
         "Q - Select objects");
    tool("Move", Tool::Move, ImGuiKey_W,
         "W - Move objects");
    tool("Rotate", Tool::Rotate, ImGuiKey_E,
         "E - Rotate objects");
    tool("Place", Tool::Place, ImGuiKey_P,
         "P - Place assets");
    tool("Sculpt", Tool::Sculpt, ImGuiKey_T,
         "T - Sculpt terrain");
    tool("Paint", Tool::Paint, ImGuiKey_B,
         "B - Paint terrain");
    tool("Erase", Tool::Erase, ImGuiKey_X,
         "X - Remove objects");

    actions.undo = ImGui::Button("Undo");
    ImGui::SameLine();
    actions.redo = ImGui::Button("Redo");

    ImGui::SameLine();

    if (ImGui::Button("View"))
        ImGui::OpenPopup("StudioViewOptions");

    if (ImGui::BeginPopup("StudioViewOptions")) {
        ImGui::Checkbox("Inspector", &session.inspector);
        ImGui::Checkbox("Asset library", &session.assetLibrary);
        ImGui::Checkbox("Advanced tools", &session.diagnostics);
        ImGui::EndPopup();
    }

    return actions;
}

}
