#pragma once

namespace eld::platform
{
    class Window;
}

namespace eld::render
{
    class Renderer;
}

namespace eld::runtime
{
    class Runtime;
}

namespace eld::app::client
{
    int run(
        platform::Window& window,
        render::Renderer& renderer,
        runtime::Runtime& runtime
    );
}
