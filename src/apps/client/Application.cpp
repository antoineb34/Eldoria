#include "Application.h"
#include "host/Host.h"
#include "runtime/Runtime.h"

#include <chrono>

namespace eld::app::client
{
    int run(Host& host, runtime::Runtime& runtime)
    {
        using Clock = std::chrono::steady_clock;
        auto previousTime = Clock::now();

        while (host.processEvents())
        {
            const auto currentTime = Clock::now();
            const float deltaTime = std::chrono::duration<float>(currentTime - previousTime).count();
            previousTime = currentTime;

            const auto& target = host.renderer().backbuffer();
            runtime.frame(deltaTime, host.input(), target);

            if (!target.viewport().empty())
                host.present();
        }

        return 0;
    }
}
