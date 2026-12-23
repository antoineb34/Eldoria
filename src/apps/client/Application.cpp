#include "Application.h"
#include "runtime/Runtime.h"
#include "host/Window.h"

#include <chrono>

namespace eld::app::client
{
    int run(host::Window& window, runtime::Runtime& runtime)
    {
        using Clock = std::chrono::steady_clock;

        auto previousTime = Clock::now();

        while (window.processEvents())
        {
            const auto currentTime = Clock::now();

            const float deltaTime =
                std::chrono::duration<float>(
                    currentTime - previousTime
                ).count();

            previousTime = currentTime;

            const auto size = window.drawableSize();

            runtime.frame(
                deltaTime,
                window.input(),
                size.width,
                size.height
            );

            if (size.width > 0 && size.height > 0)
            {
                window.present();
            }
        }

        return 0;
    }
}
