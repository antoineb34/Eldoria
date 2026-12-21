
#include "studio/StudioToolbar.h"
#include <imgui.h>
#include "ui/IconButton.h"

using eld::elforge::ui::Icon;
using eld::elforge::ui::iconButton;

namespace eld::studio {

ToolbarActions renderWorldToolbar(EditorSession& session) {
    ToolbarActions actions;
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
