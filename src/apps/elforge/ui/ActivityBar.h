#pragma once

#include <initializer_list>

#include <imgui.h>

#include "ui/IconButton.h"

namespace eld::elforge::ui {

struct ActivityEntry {
    int id;
    Icon icon;
    const char* label;
};

inline int activityBar(
    const char* id,
    std::initializer_list<ActivityEntry> entries,
    int selected,
    float height
) {
    ImGui::PushID(id);

    ImGui::PushStyleVar(
        ImGuiStyleVar_WindowPadding,
        ImVec2(3.f, 4.f));

    ImGui::PushStyleVar(
        ImGuiStyleVar_ItemSpacing,
        ImVec2(0.f, 4.f));

    ImGui::BeginChild(
        "##ActivityBar",
        ImVec2(42.f, height),
        true);

    ImGui::PushStyleColor(
        ImGuiCol_Button,
        ImVec4(0.f, 0.f, 0.f, 0.f));

    for (const auto& entry : entries) {
        ImGui::PushID(entry.id);

        if (iconButton(
                "Activity",
                entry.icon,
                entry.label,
                ImVec2(34.f, 34.f),
                selected == entry.id)) {
            selected = entry.id;
        }

        if (selected == entry.id) {
            const auto minimum =
                ImGui::GetItemRectMin();

            const auto maximum =
                ImGui::GetItemRectMax();

            ImGui::GetWindowDrawList()->AddRectFilled(
                ImVec2(minimum.x, minimum.y + 4.f),
                ImVec2(minimum.x + 2.f, maximum.y - 4.f),
                ImGui::GetColorU32(ImGuiCol_CheckMark),
                1.f);
        }

        ImGui::PopID();
    }

    ImGui::PopStyleColor();
    ImGui::EndChild();

    ImGui::PopStyleVar(2);
    ImGui::PopID();

    return selected;
}

} // namespace eld::elforge::ui
