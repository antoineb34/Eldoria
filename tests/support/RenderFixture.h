#pragma once

#include "platform/Window.h"
#include "render/backend/opengl/Context.h"

#include <glad/gl.h>
#include <stdexcept>

namespace eld::test {

class OffscreenRenderFixture {
public:
    explicit OffscreenRenderFixture(int width = 32, int height = 32)
        : window_("Eldoria test fixture", width, height,
            platform::GraphicsApi::OpenGL, platform::Window::Mode::Offscreen),
          context_(window_) {
        if (!context_.native() || !GLAD_GL_VERSION_3_3) {
            throw std::runtime_error("Cannot initialize the offscreen OpenGL fixture");
        }
    }

private:
    platform::Window window_;
    render::opengl::Context context_;
};

}
