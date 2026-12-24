#pragma once

namespace eld::platform
{
    class Window;
}

namespace eld::runtime
{
    class Runtime;
}

namespace eld::app::client
{
    int run(
        platform::Window& window,
        runtime::Runtime& runtime
    );
}
