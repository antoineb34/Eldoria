#include "Video.h"

#include <SDL3/SDL.h>

#include <stdexcept>

namespace eld::platform
{
    Video::Video()
    {
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
            throw std::runtime_error(SDL_GetError());
    }

    Video::~Video()
    {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }
}
