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

        while (window_.processEvents(input_, ui::UI::processEvent))
        {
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
