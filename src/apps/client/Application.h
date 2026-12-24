#pragma once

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
        render::Renderer& renderer,
        runtime::Runtime& runtime
    );
}
