#include "Application.h"
#include "Options.h"

#include <chrono>
#include <cstdlib>
#include <thread>

namespace eld::app::editor
{
    Application::Application(const Options& options)
        : window_("Eldoria Editor", options.width, options.height),
          renderer_(window_),
          ui_(window_)
    {
    }

    int Application::run()
    {
        window_.show();

        const auto windowId = window_.id();

        while (true)
        {
            input_.beginFrame();

            bool closeRequested = false;
            SDL_Event event;
            while (window_.pollEvent(event))
            {
                input_.handleEvent(event, windowId);
                ui_.handleEvent(event);

                if (event.type == SDL_EVENT_QUIT ||
                    (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == windowId))
                    closeRequested = true;
            }

            if (!window_.hasKeyboardFocus() || window_.minimized())
                input_.releaseAll();

            if (closeRequested)
                break;

            if (!ui_.beginFrame())
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
                continue;
            }

            renderer_.clear(0.08f, 0.09f, 0.11f);
            ui_.render();
            renderer_.present();
        }

        return EXIT_SUCCESS;
    }
}
