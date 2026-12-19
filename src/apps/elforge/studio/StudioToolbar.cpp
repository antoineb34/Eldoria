
#include "studio/StudioToolbar.h"
#include <imgui.h>
#include "ui/IconButton.h"

using eld::elforge::ui::Icon;
using eld::elforge::ui::iconButton;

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

ToolbarActions renderStudioToolbar(EditorSession& session, bool compact) {
    ToolbarActions actions;

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("ELFORGE");
    ImGui::SameLine(0, 24);

    const auto domain = [&](const char* label, StudioDomain value) {
        if (tab(label, session.domain() == value))
            session.activateDomain(value);
        ImGui::SameLine();
    };
    domain("Assets", StudioDomain::Assets);
    domain("World", StudioDomain::World);
    domain("Game", StudioDomain::Game);

    ImGui::PushStyleColor(
        ImGuiCol_Button, ImVec4(.20f,.42f,.29f,1));
    actions.play = iconButton("PlayProject", Icon::Play, "Playtest project", ImVec2(32, ImGui::GetFrameHeight()));
    ImGui::PopStyleColor();

    if (session.domain() != StudioDomain::World) {
        ImGui::Separator();
        const auto editor = [&](const char* label, Workspace value, Icon icon) {
            if (iconButton(label, icon, label, ImVec2(32, ImGui::GetFrameHeight()), session.workspace == value)) session.activate(value);
            ImGui::SameLine();
        };
        if (session.domain() == StudioDomain::Assets) {
            editor("Definitions", Workspace::Assets, Icon::AssetComposition);
            editor("Geometry", Workspace::Modeling, Icon::Geometry);
            editor("Appearance", Workspace::Materials, Icon::Materials);
            editor("Motion", Workspace::Animation, Icon::Animation);
        } else {
            editor("Gameplay", Workspace::Gameplay, Icon::Gameplay);
            editor("Agents", Workspace::Agents, Icon::Diagnostics);
        }
        ImGui::NewLine();
        return actions;
    }

    ImGui::Separator();

    const bool shortcuts =
        !ImGui::GetIO().WantTextInput &&
        !ImGui::IsAnyItemActive() &&
        !ImGui::GetIO().KeyCtrl &&
        !ImGui::GetIO().KeyAlt;

    const auto tool = [&](const char* label,
                          Icon icon, Tool value,
                          ImGuiKey key,
                          const char* hint) {
        if ((iconButton(label, icon, hint, ImVec2(32, ImGui::GetFrameHeight()), session.tool == value)) ||
            (shortcuts && ImGui::IsKeyPressed(key, false)))
            session.activate(value);

        ImGui::SameLine();
    };

    tool("Select", Icon::SelectAll, Tool::Select, ImGuiKey_Q,
         "Q - Select objects");
    tool("Move", Icon::Move, Tool::Move, ImGuiKey_W,
         "W - Move objects");
    tool("Rotate", Icon::Rotate, Tool::Rotate, ImGuiKey_E,
         "E - Rotate objects");
    tool("Place", Icon::AssetComposition, Tool::Place, ImGuiKey_P,
         "P - Place assets");
    tool("Sculpt", Icon::Structure, Tool::Sculpt, ImGuiKey_T,
         "T - Sculpt terrain");
    tool("Paint", Icon::Surface, Tool::Paint, ImGuiKey_B,
         "B - Paint terrain");
    tool("Erase", Icon::Erase, Tool::Erase, ImGuiKey_X,
         "X - Remove objects");

    actions.undo = iconButton("WorldUndo", Icon::Undo, "Undo world edit", ImVec2(32, ImGui::GetFrameHeight()));
    ImGui::SameLine();
    actions.redo = iconButton("WorldRedo", Icon::Redo, "Redo world edit", ImVec2(32, ImGui::GetFrameHeight()));

    return actions;
}

}
