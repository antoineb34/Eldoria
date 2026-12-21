#include "views/model/ModelViewPanel.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>
#include "ui/IconButton.h"
#include "viewport/ViewerCamera.h"
#include <string>

#include <imgui.h>

#include "explorer/CacheExplorerState.h"

#include "ui/ElForgeTheme.h"
#include "ui/PanelUi.h"


namespace eld::elforge {

namespace {


const char* backgroundLabel(
    ModelBackground background
) {
    switch (background) {
        case ModelBackground::Dark:
            return "DARK";

        case ModelBackground::Light:
            return "LIGHT";

        case ModelBackground::Neutral:
        default:
            return "NEUTRAL";
    }
}


}


std::array<std::uint8_t, 4>
ModelViewOptions::backgroundColor() const {
    switch (background) {
        case ModelBackground::Dark:
            return {
                28,
                30,
                34,
                255
            };

        case ModelBackground::Light:
            return {
                185,
                185,
                185,
                255
            };

        case ModelBackground::Neutral:
        default:
            return {
                68,
                88,
                68,
                255
            };
    }
}


void ModelViewPanel::update(
    CacheExplorerState& state,
    bool hasModel
) {
    if (
        state.readOnlyViewer ||
        !hasModel ||
        state.sharedTransformDrag ||
        !options_.autoRotate
    ) {
        return;
    }

    state.modelTransform.rotation.y +=
        options_.autoRotateSpeed *
        std::max(
            ImGui::GetIO().DeltaTime,
            0.0f
        );
}


float ModelViewPanel::toolbarHeight(float width) {
    // Reserve room for the horizontal scrollbar on narrow viewports.
    return ToolbarHeight+(width<190.f?ImGui::GetStyle().ScrollbarSize:0.f);
}

void ModelViewPanel::renderToolbar(CacheExplorerState& state) {
    if (!state.activeRenderModel)
        return;

    // Only authoring and focus controls occupy the top row.
    struct Action {
        const char* id;
        ui::Icon icon;
        const char* tooltip;
        bool selected;
        bool enabled;
        std::function<void()> invoke;
    };
    std::vector<Action> actions;
    actions.reserve(14);
    const auto add = [&](const char* id, ui::Icon icon, const char* tooltip,
                         bool selected, bool enabled, std::function<void()> invoke) {
        actions.push_back({id, icon, tooltip, selected, enabled, std::move(invoke)});
    };
    bool selectionPopupRequested=false;
    if (state.readOnlyViewer) {
        if (state.explorerGeometryAvailable) {
            add("EditGeometry",ui::Icon::Geometry,"Edit component geometry",false,true,
                [&state]{state.explorerGeometryRequest=ViewportGizmoMode::Move;});
        }
        if (state.npcScaleTarget && state.npcScaleTarget->key == state.selection.key)
            add("NpcScale",ui::Icon::Scale,"Scale NPC appearance [R]",state.npcScaleTool,true,
                [&state]{state.npcScaleTool=!state.npcScaleTool; state.viewerColorPick=false;});
        if (state.explorerRecolorAvailable)
            add("PickColor",ui::Icon::Materials,"Pick a model face color to recolor",state.viewerColorPick,true,
                [&state]{state.viewerColorPick=!state.viewerColorPick; state.npcScaleTool=false; state.viewerAutoOrbit=false;});
    } else {
        const bool shared = state.selection.key.starts_with("forge/shared-model/");
        if (shared && state.studioGeometryTools) {
            const int current=state.studioElementMode?state.studioElementKind+1:0;
            const ui::Icon modeIcons[]={ui::Icon::Geometry,ui::Icon::Vertices,ui::Icon::Edges,ui::Icon::Surface};
            add("SelectionMode",modeIcons[std::clamp(current,0,3)],"Selection mode",current!=0,true,
                [&selectionPopupRequested]{selectionPopupRequested=true;});
        }
        if (shared || state.showViewportGizmo) {
            const bool editable = !shared || (state.studioMoveAllowed &&
                state.studioSelectedMesh && !state.studioBoxSelect);
            const auto mode = [&](const char* id, ui::Icon icon, const char* tooltip,
                                  ViewportGizmoMode value) {
                add(id, icon, tooltip, state.viewportGizmoMode == value, editable,
                    [&state, value] { state.viewportGizmoMode = value; });
            };
            mode("Move", ui::Icon::Move, "Move [W]", ViewportGizmoMode::Move);
            mode("Rotate", ui::Icon::Rotate, "Rotate [E]", ViewportGizmoMode::Rotate);
            mode("Scale", ui::Icon::Scale, "Scale [R]", ViewportGizmoMode::Scale);
        }
    }

    add("Focus", ui::Icon::Focus, "Focus asset [F]", false, true,
        [&state] { viewer::focusAsset(state); });
    constexpr float ButtonWidth = 26.f;
    constexpr float ButtonGap = 3.f;
    constexpr float ButtonHeight = 24.f;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4, 3));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ButtonGap, 2));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ui::themePalette().hudBackground);
    ImGui::BeginChild("##ModelGraphicsToolbar", ImVec2(0, toolbarHeight(ImGui::GetContentRegionAvail().x)), true,
        ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    for (std::size_t i=0;i<actions.size();++i) {
        if (i) ImGui::SameLine(0,ButtonGap);
        const auto& action=actions[i];
        ImGui::BeginDisabled(!action.enabled);
        const bool clicked=ui::iconButton(action.id,action.icon,action.tooltip,
            ImVec2(ButtonWidth,ButtonHeight),action.selected);
        ImGui::EndDisabled();
        if (clicked) action.invoke();
    }
    if (selectionPopupRequested) ImGui::OpenPopup("##GeometrySelectionMode");
    if (ImGui::BeginPopup("##GeometrySelectionMode")) {
        const char* names[]={"Object","Vertex","Edge","Face"};
        const int current=state.studioElementMode?state.studioElementKind+1:0;
        for (int mode=0;mode<4;++mode) {
            if (ImGui::MenuItem(names[mode],nullptr,current==mode)) {
                state.studioElementMode=mode!=0;
                if (mode) state.studioElementKind=mode-1;
                state.studioElements.clear();
                if (!mode) state.studioBoxSelect=false;
            }
        }
        if (state.studioElementMode) {
            ImGui::Separator();
            ImGui::Checkbox("Box select (X-ray)",&state.studioBoxSelect);
            if (ImGui::MenuItem("Clear selection",nullptr,false,!state.studioElements.empty()))
                state.studioElements.clear();
            if (!state.studioElements.empty()) {
                const auto item=[&](const char* label,int action){
                    if (ImGui::MenuItem(label)) state.studioGeometryAction=action;
                };
                if (state.studioElementKind==2) {
                    item("Extrude",1); item("Inset",2); item("Bevel",3);
                    item("Subdivide",4); item("Delete faces",5);
                } else if (state.studioElementKind==1) {
                    item("Split edges",6); item("Dissolve edges",7);
                }
            }
        }
        ImGui::EndPopup();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}


const ModelViewOptions&
ModelViewPanel::options() const {
    return options_;
}


float ModelViewPanel::displayToolbarHeight(float width) {
    return ToolbarHeight+(width<300.f?ImGui::GetStyle().ScrollbarSize:0.f);
}

void ModelViewPanel::renderDisplayToolbar(CacheExplorerState& state) {
    if (!state.activeRenderModel) return;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(4,3));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(3,2));
    ImGui::PushStyleColor(ImGuiCol_ChildBg,ui::themePalette().hudBackground);
    ImGui::BeginChild("##ModelDisplayToolbar",ImVec2(0,displayToolbarHeight(ImGui::GetContentRegionAvail().x)),true,
        ImGuiWindowFlags_HorizontalScrollbar|ImGuiWindowFlags_NoScrollWithMouse);
    auto toggle=[&](const char* id,ui::Icon icon,const char* label,bool& value) {
        if (ui::iconButton(id,icon,label,ImVec2(26,24),value)) value=!value;
        ImGui::SameLine(0,3);
    };
    toggle("Surface",ui::Icon::Surface,"Rendered surface",options_.showSolid);
    toggle("Wireframe",ui::Icon::Edges,"Triangle wireframe",options_.showWireframe);
    toggle("Vertices",ui::Icon::Vertices,"Vertices",options_.showVertices);
    toggle("Normals",ui::Icon::Normals,"Face normals",options_.showFaceNormals);
    toggle("Bounds",ui::Icon::Bounds,"Bounding box",options_.showBounds);
    toggle("Grid",ui::Icon::Grid,"Reference grid",state.showEditorGrid);
    if (state.readOnlyViewer) toggle("Orbit",ui::Icon::Orbit,"Automatic camera orbit",state.viewerAutoOrbit);
    else toggle("Rotate",ui::Icon::Orbit,"Automatic preview rotation",options_.autoRotate);
    if (ImGui::Button("Display",ImVec2(0,24))) ImGui::OpenPopup("##DisplaySettings");
    if (ImGui::BeginPopup("##DisplaySettings")) {
        ImGui::SeparatorText("Background");
        for (int i=0;i<3;++i) {
            const auto bg=static_cast<ModelBackground>(i);
            if (ImGui::MenuItem(backgroundLabel(bg),nullptr,options_.background==bg)) options_.background=bg;
        }
        if (!state.readOnlyViewer) {
            ImGui::SetNextItemWidth(120);
            ImGui::DragFloat("Rotation speed",&options_.autoRotateSpeed,.05f,-3.f,3.f,"%.2f rad/s");
        }
        ImGui::EndPopup();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

} // namespace eld::elforge
