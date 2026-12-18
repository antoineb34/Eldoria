#pragma once

#include <algorithm>
#include <imgui.h>

namespace eld::elforge::ui {

inline float horizontalSplitter(
    const char* id,
    float width,
    float height,
    float minimum,
    float maximum,
    bool resizeFromRight = false
) {
    ImGui::InvisibleButton(
        id, ImVec2(5.f, height));

    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();

    if (hovered || active) {
        ImGui::SetMouseCursor(
            ImGuiMouseCursor_ResizeEW);

        const auto a = ImGui::GetItemRectMin();
        const auto b = ImGui::GetItemRectMax();

        const float x = (a.x + b.x) * .5f;

        ImGui::GetWindowDrawList()->AddLine(
            ImVec2(x, a.y),
            ImVec2(x, b.y),
            ImGui::GetColorU32(
                active
                    ? ImGuiCol_CheckMark
                    : ImGuiCol_Border),
            active ? 2.f : 1.f);
    }

    if (active) {
        const float direction =
            resizeFromRight ? -1.f : 1.f;

        width += ImGui::GetIO().MouseDelta.x *
            direction;
    }

    return std::clamp(
        width, minimum, maximum);
}

} // namespace eld::elforge::ui
