#pragma once

#include <initializer_list>
#include <cstdint>
#include <algorithm>
#include <vector>
#include <imgui.h>

#include "ui/IconButton.h"
#include "ui/PropertyTable.h"

namespace eld::elforge::ui {

enum class InspectorCategory {
    Identity,
    Geometry,
    Appearance,
    Materials,
    Animation,
    Gameplay,
    Interaction,
    Collision,
    Storage,
    Diagnostics,
    Transform
};

struct CategoryEntry {
    InspectorCategory category;
    Icon icon;
    const char* label;
};

class InspectorCategories {
public:
    inline static std::uint32_t explorerSections = 1u;
    explicit InspectorCategories(
        std::initializer_list<CategoryEntry> entries,
        bool ownChild=true,std::uint32_t* sections=nullptr
    ) : ownChild_(ownChild), sections_(sections?*sections:explorerSections) {
        entries_.assign(entries.begin(),entries.end());

        if (ownChild_) ImGui::BeginChild(
            "##InspectorDrawers",
            ImVec2(0,0),false);

    }

    ~InspectorCategories() {
        if (ownChild_) ImGui::EndChild();
    }

    InspectorCategories(const InspectorCategories&) = delete;

    bool section(
        InspectorCategory category,
        const char* title
    ) {
        const auto entry = std::find_if(
            entries_.begin(),entries_.end(),
            [&](const CategoryEntry& value) {
                return value.category == category;
            });

        if (entry == entries_.end())
            return false;

        ImGui::PushID(static_cast<int>(category));

        const auto bit = 1u << static_cast<unsigned>(category);
        const bool reveal = !PropertyTable::filter.empty() ||
            (PropertyTable::focusedOpcode && PropertyTable::scrollToFocusedProperty);
        bool open = reveal || (sections_ & bit);

        const auto origin = ImGui::GetCursorScreenPos();

        const float width = std::max(
            1.f,ImGui::GetContentRegionAvail().x);

        constexpr float height = 28.f;
        const bool clicked=ImGui::InvisibleButton("Drawer",ImVec2(width,height));
        const bool hovered=ImGui::IsItemHovered();
        if (clicked) {
            open=!open;
            if (open) sections_|=bit;
            else sections_&=~bit;
            if (reveal) open=true;
        }
        auto* draw=ImGui::GetWindowDrawList();
        draw->AddRectFilled(origin,ImVec2(origin.x+width,origin.y+height),
            ImGui::GetColorU32(hovered?ImGuiCol_HeaderHovered:open?ImGuiCol_Header:ImGuiCol_FrameBg),3.f);
        draw->AddText(ImVec2(origin.x+7.f,origin.y+(height-ImGui::GetTextLineHeight())*.5f),
            ImGui::GetColorU32(ImGuiCol_Text),title);
        const ImVec2 c{origin.x+width-14.f,origin.y+height*.5f};
        const auto color=ImGui::GetColorU32(ImGuiCol_Text);
        if (open) {
            draw->AddLine({c.x-4,c.y-2},{c.x,c.y+2},color,1.5f);
            draw->AddLine({c.x,c.y+2},{c.x+4,c.y-2},color,1.5f);
        } else {
            draw->AddLine({c.x-2,c.y-4},{c.x+2,c.y},color,1.5f);
            draw->AddLine({c.x+2,c.y},{c.x-2,c.y+4},color,1.5f);
        }

        ImGui::PopID();

        if (open)
            ImGui::Spacing();

        return open;
    }

private:
    std::vector<CategoryEntry> entries_;
    bool ownChild_;
    std::uint32_t& sections_;


};

}
