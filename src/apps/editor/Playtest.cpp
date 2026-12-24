#include "Playtest.h"

namespace eld::app::editor
{
    Playtest::Playtest(asset::Assets& assets, render::Renderer& renderer, world::TilePosition spawn)
        : session_(spawn), runtime_(assets, session_, renderer), viewport_(renderer)
    {
    }

    void Playtest::releaseInput()
    {
        input_.beginFrame();
        input_.releaseAll();
    }

    void Playtest::draw(float deltaTime, const platform::Input& input)
    {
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
