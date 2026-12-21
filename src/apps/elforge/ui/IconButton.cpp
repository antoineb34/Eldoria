#include "ui/IconButton.h"

#include <algorithm>
#include <cmath>

namespace eld::elforge::ui {

namespace {

void drawPlay(
    ImDrawList* d,
    ImVec2 c,
    float r,
    ImU32 color
) {
    d->AddTriangleFilled(
        ImVec2(c.x - r * 0.38f, c.y - r * 0.58f),
        ImVec2(c.x - r * 0.38f, c.y + r * 0.58f),
        ImVec2(c.x + r * 0.55f, c.y),
        color
    );
}


void drawPause(
    ImDrawList* d,
    ImVec2 c,
    float r,
    ImU32 color
) {
    const float w = r * 0.22f;

    d->AddRectFilled(
        ImVec2(c.x - r * 0.42f, c.y - r * 0.58f),
        ImVec2(c.x - r * 0.42f + w, c.y + r * 0.58f),
        color
    );

    d->AddRectFilled(
        ImVec2(c.x + r * 0.18f, c.y - r * 0.58f),
        ImVec2(c.x + r * 0.18f + w, c.y + r * 0.58f),
        color
    );
}


void drawChevron(
    ImDrawList* d,
    ImVec2 c,
    float r,
    ImU32 color,
    bool right
) {
    const float direction = right ? 1.0f : -1.0f;

    d->AddLine(
        ImVec2(c.x - direction * r * 0.30f, c.y - r * 0.48f),
        ImVec2(c.x + direction * r * 0.24f, c.y),
        color,
        2.0f
    );

    d->AddLine(
        ImVec2(c.x + direction * r * 0.24f, c.y),
        ImVec2(c.x - direction * r * 0.30f, c.y + r * 0.48f),
        color,
        2.0f
    );
}


void drawStep(
    ImDrawList* d,
    ImVec2 c,
    float r,
    ImU32 color,
    bool forward
) {
    const float direction = forward ? 1.0f : -1.0f;

    const float barX =
        c.x + direction * r * 0.52f;

    d->AddLine(
        ImVec2(barX, c.y - r * 0.55f),
        ImVec2(barX, c.y + r * 0.55f),
        color,
        2.0f
    );

    d->AddTriangleFilled(
        ImVec2(c.x + direction * r * 0.32f, c.y),
        ImVec2(c.x - direction * r * 0.38f, c.y - r * 0.52f),
        ImVec2(c.x - direction * r * 0.38f, c.y + r * 0.52f),
        color
    );
}


void drawRestart(
    ImDrawList* d,
    ImVec2 c,
    float r,
    ImU32 color
) {
    d->PathArcTo(
        c,
        r * 0.58f,
        -2.70f,
        2.15f,
        18
    );

    d->PathStroke(
        color,
        false,
        2.0f
    );

    d->AddTriangleFilled(
        ImVec2(c.x - r * 0.70f, c.y - r * 0.12f),
        ImVec2(c.x - r * 0.24f, c.y - r * 0.52f),
        ImVec2(c.x - r * 0.12f, c.y + r * 0.04f),
        color
    );
}


void drawInfo(
    ImDrawList* d,
    ImVec2 c,
    float r,
    ImU32 color
) {
    d->AddCircle(
        c,
        r * 0.70f,
        color,
        20,
        1.8f
    );

    d->AddCircleFilled(
        ImVec2(c.x, c.y - r * 0.30f),
        std::max(1.1f, r * 0.09f),
        color
    );

    d->AddLine(
        ImVec2(c.x, c.y - r * 0.02f),
        ImVec2(c.x, c.y + r * 0.40f),
        color,
        2.0f
    );
}


void drawDownload(
    ImDrawList* d,
    ImVec2 c,
    float r,
    ImU32 color
) {
    d->AddLine(
        ImVec2(c.x, c.y - r * 0.62f),
        ImVec2(c.x, c.y + r * 0.18f),
        color,
        2.0f
    );

    d->AddTriangleFilled(
        ImVec2(c.x, c.y + r * 0.55f),
        ImVec2(c.x - r * 0.36f, c.y + r * 0.12f),
        ImVec2(c.x + r * 0.36f, c.y + r * 0.12f),
        color
    );

    d->AddLine(
        ImVec2(c.x - r * 0.55f, c.y + r * 0.68f),
        ImVec2(c.x + r * 0.55f, c.y + r * 0.68f),
        color,
        2.0f
    );
}


void drawMove(ImDrawList* d,ImVec2 c,float r,ImU32 color) {
    const auto p=[&](float x,float y){return ImVec2(c.x+x*r,c.y+y*r);};
    const auto line=[&](float x,float y,float a,float b){d->AddLine(p(x,y),p(a,b),color,1.55f);};
    line(-.80f,0,.80f,0); line(0,-.80f,0,.80f);
    for (float sign:{-1.f,1.f}) {
        line(sign*.80f,0,sign*.49f,-.29f); line(sign*.80f,0,sign*.49f,.29f);
        line(0,sign*.80f,-.29f,sign*.49f); line(0,sign*.80f,.29f,sign*.49f);
    }
}

void drawRotate(ImDrawList* d,ImVec2 c,float r,ImU32 color) {
    d->PathArcTo(c,r*.70f,-1.45f,3.72f,28);
    d->PathStroke(color,0,1.55f);
    // Open arrowhead, tangent to the rotation path.
    const auto p=[&](float x,float y){return ImVec2(c.x+x*r,c.y+y*r);};
    d->AddLine(p(-.59f,-.38f),p(-.87f,-.20f),color,1.55f);
    d->AddLine(p(-.59f,-.38f),p(-.44f,-.02f),color,1.55f);
    d->AddCircleFilled(c,std::max(1.f,r*.10f),color,12);
}

void drawScale(ImDrawList* d,ImVec2 c,float r,ImU32 color) {
    const auto p=[&](float x,float y){return ImVec2(c.x+x*r,c.y+y*r);};
    d->AddRect(p(-.77f,-.10f),p(.10f,.77f),color,0,0,1.55f);
    d->AddLine(p(-.20f,.20f),p(.78f,-.78f),color,1.55f);
    d->AddLine(p(.78f,-.78f),p(.23f,-.78f),color,1.55f);
    d->AddLine(p(.78f,-.78f),p(.78f,-.23f),color,1.55f);
}

void drawGrid(
    ImDrawList* d,
    ImVec2 c,
    float r,
    ImU32 color
) {
    constexpr float positions[] = {
        -0.48f,
        0.0f,
        0.48f
    };

    for (float position : positions) {
        d->AddLine(
            ImVec2(c.x + r * position, c.y - r * 0.58f),
            ImVec2(c.x + r * position, c.y + r * 0.58f),
            color,
            1.3f
        );

        d->AddLine(
            ImVec2(c.x - r * 0.58f, c.y + r * position),
            ImVec2(c.x + r * 0.58f, c.y + r * position),
            color,
            1.3f
        );
    }
}


void drawFocus(
    ImDrawList* d,
    ImVec2 c,
    float r,
    ImU32 color
) {
    d->AddCircle(
        c,
        r * 0.44f,
        color,
        16,
        1.8f
    );

    d->AddCircleFilled(
        c,
        r * 0.10f,
        color
    );

    d->AddLine(
        ImVec2(c.x, c.y - r * 0.72f),
        ImVec2(c.x, c.y - r * 0.48f),
        color,
        1.8f
    );

    d->AddLine(
        ImVec2(c.x, c.y + r * 0.48f),
        ImVec2(c.x, c.y + r * 0.72f),
        color,
        1.8f
    );

    d->AddLine(
        ImVec2(c.x - r * 0.72f, c.y),
        ImVec2(c.x - r * 0.48f, c.y),
        color,
        1.8f
    );

    d->AddLine(
        ImVec2(c.x + r * 0.48f, c.y),
        ImVec2(c.x + r * 0.72f, c.y),
        color,
        1.8f
    );
}

}


bool iconButton(
    const char* id,
    Icon icon,
    const char* tooltip,
    ImVec2 size,
    bool selected
) {
    ImGui::PushID(
        id
    );

    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 3.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);

    ImGui::PushStyleColor(
        ImGuiCol_Button,
        selected
            ? ImGui::GetStyleColorVec4(ImGuiCol_Header)
            : ImVec4(0,0,0,0));

    const bool pressed =
        ImGui::Button("##IconButton", size);

    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);

    const ImVec2 minimum =
        ImGui::GetItemRectMin();

    const ImVec2 maximum =
        ImGui::GetItemRectMax();

    const ImVec2 center{
        (minimum.x + maximum.x) * 0.5f,
        (minimum.y + maximum.y) * 0.5f
    };

    const float radius = std::min(10.f,std::max(3.f,(std::min(maximum.x-minimum.x,maximum.y-minimum.y)-5.f)*.5f));

    ImDrawList* drawList =
        ImGui::GetWindowDrawList();

    const ImU32 color =
        ImGui::GetColorU32(
            ImGuiCol_Text
        );


    const auto p = [&](float x, float y) {
        return ImVec2(
            center.x + x * radius,
            center.y + y * radius);
    };

    const auto line = [&](float x, float y, float a, float b) {
        drawList->AddLine(p(x,y),p(a,b),color,1.4f);
    };

    switch (icon) {
        case Icon::Axes:
            line(0,.72f,0,-.75f); line(0,.30f,.78f,-.14f); line(0,.30f,-.78f,-.14f);
            line(0,-.75f,-.20f,-.48f); line(0,-.75f,.20f,-.48f);
            line(.78f,-.14f,.45f,-.17f); line(.78f,-.14f,.64f,.16f);
            line(-.78f,-.14f,-.45f,-.17f); line(-.78f,-.14f,-.64f,.16f);
            break;
        case Icon::Orbit: {
            drawList->AddCircle(center,radius*.36f,color,24,1.45f);
            const auto a=p(-.85f,.36f), m=p(0,.66f), c=p(.85f,-.36f);
            drawList->AddBezierQuadratic(a,m,c,color,1.45f,24);
            line(.85f,-.36f,.42f,-.37f); line(.85f,-.36f,.73f,.04f);
            break;
        }
        case Icon::Home:
            line(-.82f,-.08f,0,-.79f); line(0,-.79f,.82f,-.08f);
            line(-.60f,-.24f,-.60f,.73f); line(-.60f,.73f,.60f,.73f);
            line(.60f,.73f,.60f,-.24f);
            line(-.16f,.73f,-.16f,.15f); line(-.16f,.15f,.16f,.15f); line(.16f,.15f,.16f,.73f);
            break;
        case Icon::AssetGrid:
            for (float x : {-.75f,.12f}) {
                for (float y : {-.75f,.12f}) {
                    drawList->AddRect(
                        p(x,y),p(x+.63f,y+.63f),
                        color,1.f,0,1.4f);
                }
            }
            break;

        case Icon::AssetComposition:
            drawList->AddRect(
                p(-.3f,-.8f),p(.3f,-.25f),
                color,1.f,0,1.4f);

            line(0,-.25f,0,0);
            line(-.48f,0,.48f,0);
            line(-.48f,0,-.48f,.2f);
            line(.48f,0,.48f,.2f);

            drawList->AddRect(
                p(-.8f,.2f),p(-.16f,.8f),
                color,1.f,0,1.4f);

            drawList->AddRect(
                p(.16f,.2f),p(.8f,.8f),
                color,1.f,0,1.4f);
            break;

        case Icon::ByteRange:
            line(-.75f,-.65f,-.75f,.65f);
            line(-.75f,-.65f,-.4f,-.65f);
            line(-.75f,.65f,-.4f,.65f);

            line(.75f,-.65f,.75f,.65f);
            line(.75f,-.65f,.4f,-.65f);
            line(.75f,.65f,.4f,.65f);

            line(-.45f,0,.45f,0);
            line(-.45f,0,-.2f,-.25f);
            line(-.45f,0,-.2f,.25f);
            line(.45f,0,.2f,-.25f);
            line(.45f,0,.2f,.25f);
            break;

        case Icon::Structure:
            line(-.65f,-.65f,-.65f,.55f);
            line(-.65f,-.45f,-.2f,-.45f);
            line(-.65f,.05f,-.2f,.05f);
            line(-.65f,.55f,-.2f,.55f);

            for (float y : {-.45f,.05f,.55f})
                line(.05f,y,.75f,y);

            break;

        case Icon::Animation:
            drawList->AddRect(
                p(-.8f,-.65f),p(.8f,.65f),
                color,1.f,0,1.4f);

            for (float x : {-.48f,.48f}) {
                line(x,-.65f,x,.65f);

                for (float y : {-.25f,.25f})
                    line(x,y,x*1.65f,y);
            }
            break;

        case Icon::Collision: {
            const ImVec2 shield[] = {
                p(0,-.8f),p(.65f,-.5f),
                p(.55f,.25f),p(0,.8f),
                p(-.55f,.25f),p(-.65f,-.5f)
            };

            drawList->AddPolyline(
                shield,6,color,
                ImDrawFlags_Closed,1.4f);
            break;
        }

        case Icon::Gameplay:
            line(-.65f,-.65f,.55f,.55f);
            line(.65f,-.65f,-.55f,.55f);
            line(-.75f,.25f,-.25f,.75f);
            line(.75f,.25f,.25f,.75f);
            break;

        case Icon::Appearance: {
            const ImVec2 eye[] = {
                p(-.85f,0),p(-.4f,-.45f),
                p(0,-.55f),p(.4f,-.45f),
                p(.85f,0),p(.4f,.45f),
                p(0,.55f),p(-.4f,.45f)
            };

            drawList->AddPolyline(
                eye,8,color,
                ImDrawFlags_Closed,1.4f);

            drawList->AddCircle(
                center,radius*.24f,color,16,1.4f);
            break;
        }

        case Icon::Surface:
            drawList->AddRect(
                p(-.7f,-.7f),p(.7f,.7f),
                color,2.f,0,1.4f);
            break;

        case Icon::Edges:
            drawList->AddTriangle(
                p(0,-.8f),p(-.8f,.65f),p(.8f,.65f),
                color,1.4f);
            line(0,-.8f,0,.65f);
            break;

        case Icon::Vertices:
            line(-.65f,.6f,0,-.65f);
            line(0,-.65f,.65f,.6f);
            line(-.65f,.6f,.65f,.6f);

            for (auto v : {p(-.65f,.6f),
                           p(0,-.65f),
                           p(.65f,.6f)})
                drawList->AddCircleFilled(v,1.8f,color);
            break;

        case Icon::Normals:
            line(-.75f,.5f,.75f,.5f);
            line(-.4f,.5f,-.4f,-.6f);
            line(.4f,.5f,.4f,-.6f);
            line(-.65f,-.3f,-.4f,-.6f);
            line(-.15f,-.3f,-.4f,-.6f);
            line(.15f,-.3f,.4f,-.6f);
            line(.65f,-.3f,.4f,-.6f);
            break;

        case Icon::Bounds:
        case Icon::SelectAll:
            for (float x : {-1.f,1.f}) {
                for (float y : {-1.f,1.f}) {
                    line(x*.75f,y*.75f,x*.3f,y*.75f);
                    line(x*.75f,y*.75f,x*.75f,y*.3f);
                }
            }
            break;

        case Icon::Image:
            drawList->AddRect(
                p(-.8f,-.65f),p(.8f,.65f),
                color,2.f,0,1.4f);
            drawList->AddCircle(p(.4f,-.3f),1.5f,color);
            line(-.7f,.5f,-.15f,-.15f);
            line(-.15f,-.15f,.5f,.5f);
            break;

        case Icon::Copy:
            drawList->AddRect(
                p(-.75f,-.75f),p(.3f,.3f),
                color,2.f,0,1.4f);
            drawList->AddRect(
                p(-.3f,-.3f),p(.75f,.75f),
                color,2.f,0,1.4f);
            break;

        case Icon::Geometry: {
            const ImVec2 top{center.x, center.y-radius*.72f};
            const ImVec2 left{center.x-radius*.65f, center.y-radius*.35f};
            const ImVec2 right{center.x+radius*.65f, center.y-radius*.35f};
            const ImVec2 middle{center.x, center.y+radius*.02f};
            const ImVec2 bottom{center.x, center.y+radius*.72f};
            const ImVec2 lowerLeft{left.x, center.y+radius*.36f};
            const ImVec2 lowerRight{right.x, center.y+radius*.36f};

            const ImVec2 outline[]{
                top, right, lowerRight,
                bottom, lowerLeft, left
            };

            drawList->AddPolyline(
                outline, 6, color,
                ImDrawFlags_Closed, 1.5f);

            drawList->AddLine(left, middle, color, 1.5f);
            drawList->AddLine(right, middle, color, 1.5f);
            drawList->AddLine(middle, bottom, color, 1.5f);
            break;
        }

        case Icon::Materials:
            drawList->AddCircle(
                center,radius*.78f,color,24,1.4f);

            for (auto v : {
                p(-.32f,-.32f),
                p(.25f,-.4f),
                p(.4f,.12f),
                p(-.35f,.25f)})
                drawList->AddCircleFilled(v,1.3f,color);

            break;

        case Icon::Storage:
            drawList->AddEllipse(
                p(0,-.5f),
                ImVec2(radius*.65f,radius*.25f),
                color,0.f,24,1.4f);

            line(-.65f,-.5f,-.65f,.5f);
            line(.65f,-.5f,.65f,.5f);

            for (float y : {0.f,.5f}) {
                drawList->PathLineTo(p(-.65f,y));
                drawList->PathLineTo(p(-.35f,y+.18f));
                drawList->PathLineTo(p(.35f,y+.18f));
                drawList->PathLineTo(p(.65f,y));
                drawList->PathStroke(color,0,1.4f);
            }
            break;

        case Icon::Diagnostics: {
            const ImVec2 waveform[]{
                {center.x-radius*.75f,center.y},
                {center.x-radius*.35f,center.y},
                {center.x-radius*.12f,center.y-radius*.65f},
                {center.x+radius*.18f,center.y+radius*.65f},
                {center.x+radius*.42f,center.y},
                {center.x+radius*.75f,center.y}
            };

            drawList->AddPolyline(
                waveform, 6, color, 0, 1.7f);
            break;
        }

        case Icon::Identity:
            drawList->AddRect(
                p(-.8f,-.6f),p(.8f,.6f),
                color,2.f,0,1.4f);

            drawList->AddCircle(
                p(-.4f,-.18f),radius*.16f,
                color,12,1.3f);

            line(-.65f,.32f,-.15f,.32f);
            line(.05f,-.22f,.55f,-.22f);
            line(.05f,.1f,.55f,.1f);
            break;

        case Icon::Interaction:
            drawList->AddRect(
                {center.x-radius*.72f,center.y-radius*.6f},
                {center.x+radius*.72f,center.y+radius*.35f},
                color,2.f,0,1.5f);

            drawList->AddLine(
                {center.x-radius*.35f,center.y+radius*.35f},
                {center.x-radius*.35f,center.y+radius*.72f},
                color,1.5f);

            drawList->AddLine(
                {center.x-radius*.35f,center.y+radius*.72f},
                {center.x+radius*.1f,center.y+radius*.35f},
                color,1.5f);
            break;

        case Icon::Undo:
        case Icon::Redo: {
            const float sign = icon == Icon::Undo ? 1.f : -1.f;
            line(sign*.65f,.45f,sign*.65f,-.15f);
            line(sign*.65f,-.15f,-sign*.65f,-.15f);
            line(-sign*.65f,-.15f,-sign*.2f,-.6f);
            line(-sign*.65f,-.15f,-sign*.2f,.3f);
            break;
        }
        case Icon::Erase:
            line(-.65f,.15f,.15f,-.65f); line(.15f,-.65f,.7f,-.1f);
            line(.7f,-.1f,-.05f,.65f); line(-.05f,.65f,-.65f,.15f);
            line(-.3f,-.2f,.3f,.4f); break;
        case Icon::Plus:
            line(-.65f,0,.65f,0); line(0,-.65f,0,.65f); break;
        case Icon::Dock:
            line(-.8f,-.6f,.8f,-.6f); line(.8f,-.6f,.8f,.6f);
            line(.8f,.6f,-.8f,.6f); line(-.8f,.6f,-.8f,-.6f);
            line(-.8f,.2f,.8f,.2f); break;
        case Icon::Play:
            drawPlay(drawList, center, radius, color);
            break;

        case Icon::Pause:
            drawPause(drawList, center, radius, color);
            break;

        case Icon::StepBackward:
            drawStep(drawList, center, radius, color, false);
            break;

        case Icon::StepForward:
            drawStep(drawList, center, radius, color, true);
            break;

        case Icon::ChevronLeft:
            drawChevron(drawList, center, radius, color, false);
            break;

        case Icon::ChevronRight:
            drawChevron(drawList, center, radius, color, true);
            break;

        case Icon::Move:
            drawMove(drawList, center, radius, color);
            break;

        case Icon::Rotate:
            drawRotate(drawList, center, radius, color);
            break;

        case Icon::Scale:
            drawScale(drawList, center, radius, color);
            break;

        case Icon::Grid:
            drawGrid(drawList, center, radius, color);
            break;

        case Icon::Focus:
            drawFocus(drawList, center, radius, color);
            break;

        case Icon::Info:
            drawInfo(drawList, center, radius, color);
            break;

        case Icon::Download:
            drawDownload(drawList, center, radius, color);
            break;

        case Icon::Restart:
            drawRestart(drawList, center, radius, color);
            break;
    }

    if (
        tooltip != nullptr &&
        tooltip[0] != '\0' &&
        ImGui::IsItemHovered(
            ImGuiHoveredFlags_DelayShort
        )
    ) {
        ImGui::SetTooltip(
            "%s",
            tooltip
        );
    }

    ImGui::PopID();

    return pressed;
}

}
