#include "PlaytestLauncher.h"
#include "PlaytestWorkspace.h"
#include "platform/ui/widgets/Button.h"
#include "world/World.h"

#include <imgui.h>

#include <charconv>
#include <stdexcept>
#include <string>
#include <string_view>

namespace eld::app::editor
{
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

    std::unique_ptr<Workspace> PlaytestLauncher::draw(asset::Assets& assets, render::Renderer& renderer)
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
        if (!platform::ui::button("New playtest"))
            return nullptr;

        const world::TilePosition spawn{coordinate(x_), coordinate(y_), plane_};
        auto playtest = std::make_unique<PlaytestWorkspace>(assets, renderer, spawn, nextId_);
        ++nextId_;
        return playtest;
    }
}
