#include "Event.h"

namespace eld::platform
{
    bool pollEvent(SDL_Event& event)
    {
        return SDL_PollEvent(&event);
    }

    bool requestsClose(const SDL_Event& event, SDL_WindowID windowId)
    {
        return event.type == SDL_EVENT_QUIT ||
               (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == windowId);
    }
}
