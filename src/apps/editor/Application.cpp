#include "Application.h"
#include "Workspace.h"

#include "platform/Input.h"
#include "render/Renderer.h"
#include "platform/Window.h"
#include "render/ui/UI.h"

#include <algorithm>

namespace eld::app::editor
{
    int run(render::Renderer& renderer, asset::Assets& assets)
    {
        auto& window = renderer.window();
        render::UI ui(renderer);
        Workspace workspace(assets, renderer);
        platform::Input input;

        while (window.processEvents(input, render::UI::processEvent))
        {
            if (!ui.beginFrame())
                continue;

            workspace.draw(std::min(ui.deltaTime(), 0.1f), input);
            renderer.clear(0.08f, 0.09f, 0.11f);
            ui.render();
            renderer.present();
        }
        return 0;
    }
}
