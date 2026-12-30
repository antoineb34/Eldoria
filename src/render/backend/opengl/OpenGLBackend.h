#pragma once
#include <memory>

namespace eld::platform { class Window; }
namespace eld::render
{
    class Backend;
    class RenderTarget;
    namespace opengl
    {
        // Borrowed until the target is destroyed. Requires its current context.
        unsigned int colorTexture(const RenderTarget& target);
        std::unique_ptr<Backend> createBackend(platform::Window& window);
    }
}
