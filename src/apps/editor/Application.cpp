#include "Application.h"
#include "Options.h"

#include <chrono>
#include <cstdlib>
#include <thread>

namespace eld::app::editor
{
    Application::Application(const Options& options)
        : host_({
              .title = "Eldoria Editor",
              .width = options.width,
              .height = options.height,
              .graphicsApi = options.graphicsApi
          }),
          ui_(host_.window(), host_.renderer())
    {
    }

    int Application::run()
    {
        const Host::EventHandler forwardToUI = [this](const auto& event)
        {
            ui_.handleEvent(event);
        };

        host_.show();
        while (host_.processEvents(forwardToUI))
        {
            if (!ui_.beginFrame())
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
                continue;
            }

            auto& renderer = host_.renderer();
            renderer.clear(renderer.backbuffer(), {0.08f, 0.09f, 0.11f, 1.0f});
            ui_.render();
            host_.present();
        }

        return EXIT_SUCCESS;
    }
}
