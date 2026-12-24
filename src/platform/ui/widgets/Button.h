#pragma once

#include <imgui.h>

namespace eld::platform::ui
{
    enum class ButtonSize { Normal, Compact };

    inline bool button(const char* label, ButtonSize size = ButtonSize::Normal)
    {
        return size == ButtonSize::Compact ? ImGui::SmallButton(label) : ImGui::Button(label);
    }
}
