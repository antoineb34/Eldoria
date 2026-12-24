#include "SdlOpenGLContext.h"

#include <glad/gl.h>

#include <iostream>

namespace eld::host {

bool ensureOpenGLLoaded() {
    auto* window = SDL_GL_GetCurrentWindow();
    const auto context = SDL_GL_GetCurrentContext();
    if (!window || !context) {
        return false;
    }

    // SDL removes window properties on destruction. Playtest tabs share this context.
    constexpr auto key = "eldoria.opengl.context";
    const auto properties = SDL_GetWindowProperties(window);
    if (!properties) {
        return false;
    }
    if (SDL_GetPointerProperty(properties, key, nullptr) == context) {
        return true;
    }
    if (!gladLoadGL(reinterpret_cast<GLADloadfunc>(SDL_GL_GetProcAddress))) {
        return false;
    }
    return SDL_SetPointerProperty(properties, key, context);
}

SdlOpenGLContext::SdlOpenGLContext(
    const char* title,
    int width,
    int height,
    int majorVersion,
    int minorVersion,
    bool hidden
) {
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        std::cerr
            << "SDL_Init failed: "
            << SDL_GetError()
            << '\n';
        return;
    }

    sdlInitialized_ = true;

    if (
        !SDL_GL_SetAttribute(
            SDL_GL_CONTEXT_MAJOR_VERSION,
            majorVersion
        ) ||
        !SDL_GL_SetAttribute(
            SDL_GL_CONTEXT_MINOR_VERSION,
            minorVersion
        ) ||
        !SDL_GL_SetAttribute(
            SDL_GL_CONTEXT_PROFILE_MASK,
            SDL_GL_CONTEXT_PROFILE_CORE
        ) ||
        !SDL_GL_SetAttribute(
            SDL_GL_DEPTH_SIZE,
            24
        ) ||
        !SDL_GL_SetAttribute(
            SDL_GL_DOUBLEBUFFER,
            1
        )
    ) {
        std::cerr
            << "SDL_GL_SetAttribute failed: "
            << SDL_GetError()
            << '\n';

        cleanup();
        return;
    }

    window_ = SDL_CreateWindow(
        title,
        width,
        height,
        SDL_WINDOW_OPENGL |
            (hidden ? SDL_WINDOW_HIDDEN :
                SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY)
    );

    if (!window_) {
        std::cerr
            << "SDL_CreateWindow(OpenGL) failed: "
            << SDL_GetError()
            << '\n';

        cleanup();
        return;
    }

    context_ = SDL_GL_CreateContext(window_);

    if (!context_) {
        std::cerr
            << "SDL_GL_CreateContext failed: "
            << SDL_GetError()
            << '\n';

        cleanup();
        return;
    }

    if (!SDL_GL_MakeCurrent(window_, context_)) {
        std::cerr
            << "SDL_GL_MakeCurrent failed: "
            << SDL_GetError()
            << '\n';

        cleanup();
        return;
    }

    if (!ensureOpenGLLoaded()) {
        std::cerr << "Could not load OpenGL functions for the SDL context\n";
        cleanup();
        return;
    }
}

SdlOpenGLContext::~SdlOpenGLContext() {
    cleanup();
}

void SdlOpenGLContext::cleanup() {
    if (context_) {
        SDL_GL_DestroyContext(context_);
        context_ = nullptr;
    }

    if (window_) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }

    if (sdlInitialized_) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        sdlInitialized_ = false;
    }
}

SDL_Window* SdlOpenGLContext::window() const {
    return window_;
}

SDL_GLContext SdlOpenGLContext::context() const {
    return context_;
}

bool SdlOpenGLContext::valid() const {
    return window_ != nullptr && context_ != nullptr;
}

bool SdlOpenGLContext::makeCurrent() const {
    return valid() && SDL_GL_MakeCurrent(window_, context_);
}

bool SdlOpenGLContext::setSwapInterval(
    int interval
) const {
    if (!valid()) {
        return false;
    }

    return SDL_GL_SetSwapInterval(interval);
}

}