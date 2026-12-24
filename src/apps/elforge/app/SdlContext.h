#pragma once

#include <SDL3/SDL.h>

namespace eld::elforge {

class SdlContext {
public:

    SdlContext(
        const char* title,
        int width,
        int height
    );

    ~SdlContext();

    SDL_Window* window() const;

    SDL_Renderer* renderer() const;

private:

    bool videoInitialized_ = false;
    SDL_Window* window_ = nullptr;

    SDL_Renderer* renderer_ = nullptr;
};

}
