#pragma once

#include "platform/Window.h"

#include <glad/gl.h>
#include <stdexcept>

namespace eld::test {

class OffscreenRenderFixture {
public:
    explicit OffscreenRenderFixture(int width = 32, int height = 32)
        : context_("Eldoria test fixture", width, height) {
        if (!context_.glContext() || !gladLoadGL(reinterpret_cast<GLADloadfunc>(SDL_GL_GetProcAddress))) {
            throw std::runtime_error("Cannot initialize the offscreen OpenGL fixture");
        }
    }

private:
    platform::Window context_;
};

}
