#pragma once

#include "input/InputEvent.h"
#include <span>
#include <vector>

union SDL_Event;

namespace eld::platform
{
    struct Input
    {
        const Keyboard& keyboard() const { return keyboard_; }
        const Mouse& mouse() const { return mouse_; }
        const TextInput& text() const { return text_; }
        std::span<const InputEvent> events() const { return events_; }

        void beginFrame();
        void handleEvent(const SDL_Event& event, std::uint32_t windowId);
        void releaseAll();

    private:
        Keyboard keyboard_;
        Mouse mouse_;
        TextInput text_;
        std::vector<InputEvent> events_;
    };
}
