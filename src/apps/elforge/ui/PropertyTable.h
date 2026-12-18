#pragma once

#include <string>
#include <string_view>
#include <type_traits>

#include <imgui.h>

namespace eld::elforge::ui {

inline bool propertySection(
    const char* title,
    bool defaultOpen = true
) {
    ImGui::Spacing();

    return ImGui::CollapsingHeader(
        title,
        defaultOpen
            ? ImGuiTreeNodeFlags_DefaultOpen
            : ImGuiTreeNodeFlags_None);
}

class PropertyTable {
public:
    explicit PropertyTable(const char* id) {
        ImGui::PushStyleVar(
            ImGuiStyleVar_CellPadding,
            ImVec2(6.f, 3.f));

        active_ = ImGui::BeginTable(
            id, 2,
            ImGuiTableFlags_RowBg |
            ImGuiTableFlags_SizingStretchProp);

        if (active_) {
            ImGui::TableSetupColumn(
                "Property",
                ImGuiTableColumnFlags_WidthStretch,
                0.46f);

            ImGui::TableSetupColumn(
                "Value",
                ImGuiTableColumnFlags_WidthStretch,
                0.54f);
        }
    }

    ~PropertyTable() {
        if (active_)
            ImGui::EndTable();

        ImGui::PopStyleVar();
    }

    PropertyTable(const PropertyTable&) = delete;
    PropertyTable& operator=(const PropertyTable&) = delete;

    void row(
        const char* label,
        std::string_view value
    ) {
        if (!active_)
            return;

        ImGui::PushID(rowIndex_++);

        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);

        ImGui::PushStyleColor(
            ImGuiCol_Text,
            ImGui::GetStyleColorVec4(
                ImGuiCol_TextDisabled));

        ImGui::TextWrapped("%s", label);
        ImGui::PopStyleColor();

        ImGui::TableSetColumnIndex(1);

        const std::string text(value);

        ImGui::TextWrapped(
            "%s", text.empty() ? "-" : text.c_str());

        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "%s\nRight-click to copy",
                text.c_str());

            if (ImGui::IsMouseClicked(
                    ImGuiMouseButton_Right)) {
                ImGui::SetClipboardText(text.c_str());
            }
        }

        ImGui::PopID();
    }

    template<class T>
        requires std::is_arithmetic_v<T>
    void row(const char* label, T value) {
        if constexpr (std::is_same_v<T, bool>)
            row(label, value ? "Yes" : "No");
        else
            row(label, std::to_string(value));
    }

private:
    bool active_ = false;
    int rowIndex_ = 0;
};

} // namespace eld::elforge::ui
