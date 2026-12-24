#include "Application.h"
#include "runtime/Runtime.h"
#include "render/Renderer.h"
#include "platform/Window.h"
#include "platform/Input.h"

#include <chrono>

namespace eld::app::client
{
    int run(render::Renderer& renderer, runtime::Runtime& runtime)
    {
        using Clock = std::chrono::steady_clock;

        auto& window = renderer.window();
        platform::Input input;
        auto previousTime = Clock::now();

        while (window.processEvents(input))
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
                input,
                size.width,
                size.height
            );

            if (size.width > 0 && size.height > 0)
            {
                renderer.present();
            }
        }

        return 0;
    }
}
