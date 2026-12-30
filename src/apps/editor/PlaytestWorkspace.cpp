#include "PlaytestWorkspace.h"

#include <imgui.h>

#include <string>

namespace eld::app::editor
{
    PlaytestWorkspace::PlaytestWorkspace(asset::Assets& assets, render::Renderer& renderer,
                                         world::TilePosition spawn, unsigned id)
        : Workspace("Play " + std::to_string(id) + "  (" + std::to_string(spawn.x) + ", " +
                    std::to_string(spawn.y) + ", " + std::to_string(spawn.plane) + ")"),
          session_(spawn),
          runtime_(assets, session_, renderer),
          viewport_(renderer)
    {
    }

    void PlaytestWorkspace::releaseInput()
    {
        input_.beginFrame();
        input_.releaseAll();
    }

    void PlaytestWorkspace::draw(float deltaTime, const platform::Input& input)
    {
        ImGui::TextDisabled("Offline    |    Hold wheel + drag or use arrow keys to orbit    |    Scroll to zoom");

        if (!viewport_.prepare())
        {
            releaseInput();
            return;
        }

        viewport_.routeInput(input, input_);
        viewport_.render([&] {
            runtime_.frame(deltaTime, input_, viewport_.width(), viewport_.height());
        });
        viewport_.display();
    }
}
