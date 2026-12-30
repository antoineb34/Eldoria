#include "Host.h"
#include "platform/Event.h"

namespace eld
{
    Host::Host(const Config& config)
        : window_(config.title, config.width, config.height, config.graphicsApi),
          renderer_(window_, config.graphicsApi)
    {
    }

    void Host::show()
    {
        window_.show();
    }

    bool Host::processEvents(const EventHandler& onEvent)
    {
        input_.beginFrame();
        const auto windowId = window_.id();
        bool closeRequested = false;

        SDL_Event event;
        while (platform::pollEvent(event))
        {
            input_.handleEvent(event, windowId);
            if (onEvent)
                onEvent(event);
            if (platform::requestsClose(event, windowId))
                closeRequested = true;
        }

        if (!window_.hasKeyboardFocus() || window_.minimized())
            input_.releaseAll();

        return !closeRequested;
    }

    void Host::present()
    {
        renderer_.present();
    }
}
