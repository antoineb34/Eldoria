#pragma once

#include <SDL3/SDL.h>

namespace eld::host {

// Also supports SDL contexts created by capture and preview tools.
bool ensureOpenGLLoaded();

class SdlOpenGLContext {
public:
    SdlOpenGLContext(
        const char* title,
        int width,
        int height,
        int majorVersion = 3,
        int minorVersion = 3,
        bool hidden = false
    );

    ~SdlOpenGLContext();

    SdlOpenGLContext(const SdlOpenGLContext&) = delete;
    SdlOpenGLContext& operator=(const SdlOpenGLContext&) = delete;

    SdlOpenGLContext(SdlOpenGLContext&&) = delete;
    SdlOpenGLContext& operator=(SdlOpenGLContext&&) = delete;

    SDL_Window* window() const;
    SDL_GLContext context() const;

    bool valid() const;
    bool makeCurrent() const;
    bool setSwapInterval(int interval) const;

private:
    void cleanup();

    SDL_Window* window_ = nullptr;
    SDL_GLContext context_ = nullptr;
    bool sdlInitialized_ = false;
};

}