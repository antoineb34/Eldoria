#include "SdlContext.h"

#include <iostream>

namespace eld::elforge {

SdlContext::SdlContext(
    const char* title,
    int width,
    int height
) {

    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {

        std::cerr
            << "SDL_Init failed: "
            << SDL_GetError()
            << "\n";

        return;
    }

    videoInitialized_ = true;

    window_ =
        SDL_CreateWindow(
            title,
            width,
            height,
            SDL_WINDOW_RESIZABLE
        );

    if (!window_) {

        std::cerr
            << "SDL_CreateWindow failed: "
            << SDL_GetError()
            << "\n";

        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        videoInitialized_ = false;

        return;
    }

    renderer_ =
        SDL_CreateRenderer(
            window_,
            nullptr
        );

    if (!renderer_) {

        std::cerr
            << "SDL_CreateRenderer failed: "
            << SDL_GetError()
            << "\n";

        SDL_DestroyWindow(window_);

        window_ = nullptr;

        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        videoInitialized_ = false;

        return;
    }

    SDL_SetRenderDrawBlendMode(
        renderer_,
        SDL_BLENDMODE_BLEND
    );
}

SdlContext::~SdlContext() {

    if (renderer_) {
        SDL_DestroyRenderer(renderer_);
    }

    if (window_) {
        SDL_DestroyWindow(window_);
    }

    if (videoInitialized_) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }
}

SDL_Window* SdlContext::window() const {

    return window_;
}

SDL_Renderer* SdlContext::renderer() const {

    return renderer_;
}

}
