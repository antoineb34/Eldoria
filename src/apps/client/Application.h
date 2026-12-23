#pragma once

namespace eld::host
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
        host::Window& window,
        runtime::Runtime& runtime
    );
}
