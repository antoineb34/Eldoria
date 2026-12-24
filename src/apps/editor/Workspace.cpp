#include "Workspace.h"
#include "platform/ui/widgets/Button.h"
#include "platform/ui/widgets/TabBar.h"
#include "world/World.h"

#include <imgui.h>

#include <algorithm>
#include <charconv>
#include <exception>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace eld::app::editor
{
    namespace ui = platform::ui;

    namespace
    {
        int coordinate(std::string_view text)
        {
            int value{};
            const char* end = text.data() + text.size();
            const auto [last, error] = std::from_chars(text.data(), end, value);
            // Region IDs reserve one byte for each axis.
            constexpr int limit = 256 * world::World::RegionSize;
            if (error != std::errc{} || last != end || value < 0 || value >= limit)
                throw std::invalid_argument("Enter whole X and Y coordinates from 0 to " +
                                            std::to_string(limit - 1) + ".");
            return value;
        }
    }

    Workspace::Workspace(asset::Assets& assets, render::Renderer& renderer)
        : assets_(assets), renderer_(renderer)
    {
    }

    void Workspace::openPlaytest()
    {
        try
        {
            const world::TilePosition spawn{coordinate(x_), coordinate(y_), plane_};
            auto title = "Play " + std::to_string(nextId_) + "  (" +
                         std::to_string(spawn.x) + ", " + std::to_string(spawn.y) +
                         ", " + std::to_string(spawn.plane) + ")";
            tabs_.push_back({std::move(title), std::make_unique<Playtest>(assets_, renderer_, spawn)});
            ++nextId_;
            error_.clear();
        }
        catch (const std::exception& error)
        {
            error_ = error.what();
        }
    }

    void Workspace::drawToolbar()
    {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("X");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(76);
        ImGui::InputText("##x", x_, sizeof(x_), ImGuiInputTextFlags_CharsDecimal);
        ImGui::SameLine();
        ImGui::TextUnformatted("Y");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(76);
        ImGui::InputText("##y", y_, sizeof(y_), ImGuiInputTextFlags_CharsDecimal);
        if (ImGui::GetContentRegionAvail().x > 430)
            ImGui::SameLine();
        ImGui::TextUnformatted("Plane");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(60);
        static_assert(world::Region::PlaneCount == 4);
        ImGui::Combo("##plane", &plane_, "0\0" "1\0" "2\0" "3\0");
        ImGui::SameLine();
        if (ui::button("New playtest"))
            openPlaytest();

        if (!error_.empty())
        {
            ImGui::TextWrapped("%s", error_.c_str());
            if (ui::button("Dismiss", ui::ButtonSize::Compact))
                error_.clear();
        }
        ImGui::Separator();
    }

    void Workspace::drawTabs(float deltaTime, const platform::Input& input)
    {
        if (tabs_.empty())
        {
            ImGui::Spacing();
            ImGui::TextUnformatted("Offline playtests");
            ImGui::TextWrapped("Choose a starting tile above and click New playtest. "
                               "Each tab has its own session and camera.");
            return;
        }

        const ui::TabBar bar("Playtests");
        if (!bar)
            return;

        for (auto& tab : tabs_)
        {
            const ui::TabItem item(tab.title.c_str(), &tab.open);
            if (!item)
            {
                tab.playtest->releaseInput();
                continue;
            }
            if (tab.open)
            {
                try
                {
                    ImGui::TextDisabled("Offline    |    Hold wheel + drag or use arrow keys to orbit    |    Scroll to zoom");
                    tab.playtest->draw(deltaTime, input);
                }
                catch (const std::exception& error)
                {
                    error_ = tab.title + " - " + error.what();
                    tab.open = false;
                }
            }
        }

        // Only successfully rendered, still-open tabs submitted an image.
        std::erase_if(tabs_, [](const Tab& tab) { return !tab.open; });
    }

    void Workspace::draw(float deltaTime, const platform::Input& input)
    {
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                               ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings;
        if (ImGui::Begin("Editor", nullptr, flags))
        {
            drawToolbar();
            drawTabs(deltaTime, input);
        }
        ImGui::End();
    }
}
