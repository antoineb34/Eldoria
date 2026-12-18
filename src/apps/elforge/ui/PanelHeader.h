#pragma once

#include <imgui.h>

namespace eld::elforge::ui {

inline void panelHeader(
    const char* title,
    const char* subtitle = nullptr
) {
    ImGui::TextUnformatted(title);

    if (subtitle && subtitle[0])
        ImGui::TextDisabled("%s", subtitle);

    ImGui::Separator();
    ImGui::Spacing();
}

} // namespace eld::elforge::ui
