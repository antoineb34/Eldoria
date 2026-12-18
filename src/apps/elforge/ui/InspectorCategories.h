#pragma once

#include <initializer_list>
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
    Diagnostics
};

struct CategoryEntry {
    InspectorCategory category;
    Icon icon;
    const char* label;
};

class InspectorCategories {
public:
    explicit InspectorCategories(
        std::initializer_list<CategoryEntry> entries
    ) {
        entries_.assign(entries.begin(),entries.end());

        ImGui::BeginChild(
            "##InspectorDrawers",
            ImVec2(0,0),false);

        storage_ = ImGui::GetStateStorage();
    }

    ~InspectorCategories() {
        ImGui::EndChild();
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

        const auto id = ImGui::GetID("DrawerOpen");

        bool open = storage_->GetBool(
            id,
            category == InspectorCategory::Identity);

        if (PropertyTable::focusedOpcode &&
            PropertyTable::scrollToFocusedProperty) {
            open = true;
            storage_->SetBool(id,true);
        }

        const auto origin = ImGui::GetCursorScreenPos();

        const float width = std::max(
            1.f,ImGui::GetContentRegionAvail().x);

        constexpr float height = 28.f;
        constexpr float iconWidth = 28.f;

        auto* draw = ImGui::GetWindowDrawList();

        draw->AddRectFilled(
            origin,
            ImVec2(origin.x+width,origin.y+height),
            ImGui::GetColorU32(
                open ? ImGuiCol_Header : ImGuiCol_FrameBg),
            3.f);

        ImGui::SetCursorScreenPos(
            ImVec2(origin.x+7.f,
                   origin.y+(height-ImGui::GetTextLineHeight())*.5f));

        ImGui::TextUnformatted(title);

        ImGui::SetCursorScreenPos(
            ImVec2(origin.x+width-iconWidth,origin.y));

        if (iconButton(
                "Drawer",entry->icon,entry->label,
                ImVec2(iconWidth,height),open)) {

            open = !open;
            storage_->SetBool(id,open);
        }

        ImGui::SetCursorScreenPos(origin);
        ImGui::Dummy(ImVec2(width,height));

        ImGui::PopID();

        if (open)
            ImGui::Spacing();

        return open;
    }

private:
    std::vector<CategoryEntry> entries_;
    ImGuiStorage* storage_ = nullptr;

};

}
