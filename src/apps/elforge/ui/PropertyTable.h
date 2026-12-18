#pragma once

#include <optional>
#include <utility>
#include <cstdint>
#include <charconv>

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
    using RecolorPair =
        std::pair<std::uint16_t,std::uint16_t>;

    inline static std::optional<RecolorPair>
        hoveredRecolor;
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
                unsigned from = 0;
                unsigned to = 0;

                const auto parse = [](
                    std::string_view value,
                    unsigned& result) {

                    const auto parsed = std::from_chars(
                        value.data(),
                        value.data()+value.size(),
                        result);

                    return parsed.ec == std::errc{} &&
                        parsed.ptr ==
                            value.data()+value.size() &&
                        result <= 65535;
                };

                if (parse(sourceValue,from) &&
                    parse(destinationValue,to)) {

                    hoveredRecolor = RecolorPair{
                        static_cast<std::uint16_t>(from),
                        static_cast<std::uint16_t>(to)
                    };
                }

                ImGui::SetTooltip(
                    "%s: %s\nRight-click to copy",
                    id,text.c_str());

                if (ImGui::IsMouseClicked(
                        ImGuiMouseButton_Right))
                    ImGui::SetClipboardText(text.c_str());
            }

            const auto a = ImGui::GetItemRectMin();
            const auto b = ImGui::GetItemRectMax();
            const auto size = ImGui::CalcTextSize(text.c_str());

            const ImVec2 position{
                (a.x+b.x-size.x)*0.5f,
                (a.y+b.y-size.y)*0.5f
            };

            const float luminance =
                color.x*0.2126f +
                color.y*0.7152f +
                color.z*0.0722f;

            const ImU32 foreground = luminance > 0.55f
                ? IM_COL32(15,15,15,255)
                : IM_COL32(255,255,255,255);

            auto* draw = ImGui::GetWindowDrawList();

            draw->PushClipRect(a,b,true);
            draw->AddText(position,foreground,text.c_str());
            draw->PopClipRect();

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
