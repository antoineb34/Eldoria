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

    void colorPair(
        const char* label,
        const ImVec4& source,
        const ImVec4& destination,
        std::string_view sourceValue,
        std::string_view destinationValue
    ) {
        if (!active_)
            return;

        ImGui::PushID(rowIndex_++);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);

        ImGui::TextDisabled("%s",label);

        ImGui::TableSetColumnIndex(1);

        const float available =
            ImGui::GetContentRegionAvail().x;

        const float spacing = 4.f;

        const float arrowWidth =
            ImGui::CalcTextSize(">").x;

        const float width =
            (available-arrowWidth-spacing*2.f)*.5f;

        const auto swatch = [&](
            const char* id,
            const ImVec4& color,
            std::string_view value
        ) {
            const std::string text(value);

            ImGui::BeginGroup();

            ImGui::ColorButton(
                id,color,
                ImGuiColorEditFlags_NoTooltip |
                ImGuiColorEditFlags_NoDragDrop |
                ImGuiColorEditFlags_NoAlpha,
                ImVec2(width,22.f));

            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip(
                    "%s: %s\nRight-click to copy",
                    id,text.c_str());

                if (ImGui::IsMouseClicked(
                        ImGuiMouseButton_Right))
                    ImGui::SetClipboardText(text.c_str());
            }

            ImGui::TextUnformatted(text.c_str());

            ImGui::EndGroup();
        };

        const float minimum =
            ImGui::CalcTextSize("65535").x;

        if (width >= minimum) {
            swatch("Source",source,sourceValue);

            ImGui::SameLine(0,spacing);
            ImGui::TextDisabled(">");

            ImGui::SameLine(0,spacing);
            swatch("Destination",
                   destination,destinationValue);
        } else {
            const std::string from(sourceValue);
            const std::string to(destinationValue);

            ImGui::TextWrapped(
                "%s > %s",from.c_str(),to.c_str());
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
