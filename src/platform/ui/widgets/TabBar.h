#pragma once

#include <imgui.h>

namespace eld::platform::ui
{
    // End each successful Begin call even when a panel exits early or throws.
    class TabBar
    {
    public:
        explicit TabBar(const char* id)
            : visible_(ImGui::BeginTabBar(id, ImGuiTabBarFlags_AutoSelectNewTabs |
                                              ImGuiTabBarFlags_FittingPolicyScroll))
        {
        }

        ~TabBar()
        {
            if (visible_)
                ImGui::EndTabBar();
        }

        TabBar(const TabBar&) = delete;
        TabBar& operator=(const TabBar&) = delete;
        explicit operator bool() const { return visible_; }

    private:
        bool visible_;
    };

    class TabItem
    {
    public:
        explicit TabItem(const char* title, bool* open = nullptr)
            : visible_(ImGui::BeginTabItem(title, open))
        {
        }

        ~TabItem()
        {
            if (visible_)
                ImGui::EndTabItem();
        }

        TabItem(const TabItem&) = delete;
        TabItem& operator=(const TabItem&) = delete;
        explicit operator bool() const { return visible_; }

    private:
        bool visible_;
    };
}
