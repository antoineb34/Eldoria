#include "Application.h"
#include "Workspace.h"

#include "platform/Input.h"
#include "platform/Window.h"
#include "platform/ui/Context.h"

#include <algorithm>

namespace eld::app::editor
{
    int run(platform::Window& window, asset::Assets& assets)
    {
        platform::ui::Context ui(window);
        Workspace workspace(assets);
        platform::Input input;

        while (window.processEvents(input, platform::ui::Context::processEvent))
        {
            if (!ui.beginFrame())
                continue;

            workspace.draw(std::min(ui.deltaTime(), 0.1f), input);
            window.clear(0.08f, 0.09f, 0.11f);
            ui.render();
            window.present();
        }
        return 0;
    }
}
