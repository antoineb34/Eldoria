#pragma once

#include <SDL3/SDL_events.h>

namespace eld::platform
{
    // SDL has one event queue for the application. Poll it on the main thread.
    bool pollEvent(SDL_Event& event);
    bool requestsClose(const SDL_Event& event, SDL_WindowID windowId);
}
