#pragma once

#include <optional>
#include <algorithm>
#include <cctype>
#include <functional>
#include <utility>
#include <cstdint>
#include <charconv>

#include <string>
#include <string_view>
#include <type_traits>

#include <imgui.h>
#include "explorer/raw/NativePropertyLink.h"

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
    inline static std::optional<unsigned>
        requestedOpcode;

    inline static std::optional<unsigned> focusedOpcode;
    inline static std::optional<NativePropertyLink> requestedRange;
    inline static bool scrollToFocusedProperty = false;


    inline static std::optional<std::uint16_t> hoveredModel;
    inline static std::string_view filter;
    inline static std::function<bool(unsigned)> modifiedOpcode;
    static bool matches(std::string_view label, std::string_view value = {}) {
        if (filter.empty()) return true;
        const auto contains = [](std::string_view text) {
            return std::search(text.begin(),text.end(),filter.begin(),filter.end(),
                [](unsigned char a,unsigned char b){return std::tolower(a)==std::tolower(b);}) != text.end();
        };
        return contains(label) || contains(value);
    }

    inline static std::function<bool(PropertyTable&,const char*,unsigned)> nativeEditor;
    inline static std::function<void(const char*,bool)> recolorEditor;

    void editRow(const char* label, unsigned opcode, const std::function<void()>& draw,
                 const std::vector<NativePropertyLink>* links = nullptr,
                 const std::function<void()>& action = {},
                 const std::function<void()>& hover = {}) {
        if (!active_) return;
        ImGui::PushID(rowIndex_++);
        ImGui::TableNextRow(0,ImGui::GetFrameHeight()); ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        const bool modified = modifiedOpcode && modifiedOpcode(opcode);
        ImGui::PushStyleColor(ImGuiCol_Text,modified ? ImVec4(.95f,.72f,.35f,1.f) :
            ImGui::GetStyleColorVec4(links && links->empty() ? ImGuiCol_TextDisabled : ImGuiCol_Text));
        ImGui::TextWrapped("%s",label);
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            if (hover) hover();
            if (links && links->empty()) {
                ImGui::SetTooltip("No corresponding bytes in the current encoding");
            } else {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (links && links->size()==1) {
                    const auto& link=links->front();
                    ImGui::SetTooltip("%s: 0x%zX–0x%zX (%zu bytes)%s",link.payload.c_str(),
                        link.range.offset,link.range.offset+link.range.size-1,link.range.size,
                        modified?"\nChanged from original":"");
                } else if (links) ImGui::SetTooltip("%zu separate encoded ranges",links->size());
                else ImGui::SetTooltip("Locate native record");
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    if (!links) requestedOpcode=opcode;
                    else if (links->size()==1) requestedRange=links->front();
                    else ImGui::OpenPopup("##NativeRanges");
                }
            }
        }
        if (links && ImGui::BeginPopup("##NativeRanges")) {
            for (std::size_t i=0;i<links->size();++i) {
                const auto& link=(*links)[i];
                ImGui::PushID(static_cast<int>(i));
                const auto caption=link.label+" · "+std::to_string(link.range.offset)+
                    " ("+std::to_string(link.range.size)+" bytes)";
                if (ImGui::Selectable(caption.c_str())) requestedRange=link;
                ImGui::PopID();
            }
            ImGui::EndPopup();
        }
        // Binary-to-property navigation scrolls the field into view without
        // leaving a persistent row color (which looked like edit selection).
        if (focusedOpcode && *focusedOpcode == opcode && scrollToFocusedProperty) {
            ImGui::SetScrollHereY(.5f);
            scrollToFocusedProperty = false;
        }
        ImGui::TableSetColumnIndex(1);
        ImGui::AlignTextToFramePadding();
        draw();
        if (action) { ImGui::TableSetColumnIndex(2); action(); }
        ImGui::PopID();
    }

    void controlRow(const char* label,const std::function<void()>& draw,
                    const std::function<void()>& action = {}) {
        if (!active_) return;
        ImGui::PushID(rowIndex_++);
        ImGui::TableNextRow(0,ImGui::GetFrameHeight());
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::TextWrapped("%s",label);
        ImGui::TableSetColumnIndex(1);
        draw();
        if (action) { ImGui::TableSetColumnIndex(2); action(); }
        ImGui::PopID();
    }

    void nativeRow(
        const char* label,
        std::string_view value,
        unsigned opcode) {

        if (!matches(label,value) && !(scrollToFocusedProperty && focusedOpcode == opcode)) { ++rowIndex_; return; }
        if (nativeEditor && nativeEditor(*this,label,opcode)) return;
        editRow(label,opcode,[&] {
            const std::string text(value);
            ImGui::TextWrapped("%s",text.empty() ? "-" : text.c_str());
            if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
                ImGui::SetClipboardText(text.c_str());
        });
    }

    template<class T>
        requires std::is_arithmetic_v<T>
    void nativeRow(
        const char* label,T value,unsigned opcode) {

        if constexpr (std::is_same_v<T,bool>)
            nativeRow(label,value ? "Yes" : "No",opcode);
        else
            nativeRow(label,std::to_string(value),opcode);
    }

    using RecolorPair =
        std::pair<std::uint16_t,std::uint16_t>;

    inline static std::optional<RecolorPair>
        hoveredRecolor;
    explicit PropertyTable(const char* id) {
        ImGui::PushStyleVar(
            ImGuiStyleVar_CellPadding,
            ImVec2(6.f, 3.f));

        active_ = ImGui::BeginTable(
            id, 3,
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
            ImGui::TableSetupColumn("Action",ImGuiTableColumnFlags_WidthFixed,ImGui::GetFrameHeight());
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
        if (!active_) return;
        if (!matches(label,value)) { ++rowIndex_; return; }

        ImGui::PushID(rowIndex_++);

        ImGui::TableNextRow(0,ImGui::GetFrameHeight());

        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();

        ImGui::PushStyleColor(
            ImGuiCol_Text,
            ImGui::GetStyleColorVec4(
                ImGuiCol_TextDisabled));

        ImGui::TextWrapped("%s", label);
        ImGui::PopStyleColor();

        ImGui::TableSetColumnIndex(1);

        const std::string text(value);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX()+ImGui::GetStyle().FramePadding.x);
        ImGui::AlignTextToFramePadding();

        ImGui::TextWrapped(
            "%s", text.empty() ? "-" : text.c_str());

        if (ImGui::IsItemHovered()) {
            if (!suppressPropertyTooltip_)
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
        if (!active_) return;
        if (!matches(label,sourceValue) && !matches(label,destinationValue)) { ++rowIndex_; return; }

        ImGui::PushID(rowIndex_++);
        ImGui::TableNextRow(0,ImGui::GetFrameHeight());
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();

        ImGui::TextDisabled("%s",label);

        ImGui::TableSetColumnIndex(1);

        const float available =
            ImGui::GetContentRegionAvail().x;

        const float spacing = 4.f;

        const float arrowWidth =
            ImGui::CalcTextSize(">").x;

        const float width =
            (available-arrowWidth-spacing*2.f)*.5f;

        bool destinationClicked = false;
        const auto swatch = [&](
            const char* id,
            const ImVec4& color,
            std::string_view value
        ) {
            const std::string text(value);

            ImGui::BeginGroup();

            const bool clicked = ImGui::ColorButton(
                id,color,
                ImGuiColorEditFlags_NoTooltip |
                ImGuiColorEditFlags_NoDragDrop |
                ImGuiColorEditFlags_NoAlpha,
                ImVec2(width,22.f));
            if (clicked && std::string_view(id)=="Destination") destinationClicked = true;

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

        if (recolorEditor) recolorEditor(label,destinationClicked);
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
    bool suppressPropertyTooltip_ = false;
    bool active_ = false;
    int rowIndex_ = 0;
};

} // namespace eld::elforge::ui
