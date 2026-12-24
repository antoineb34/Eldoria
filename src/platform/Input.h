#pragma once

#include <SDL3/SDL_scancode.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

union SDL_Event;

namespace eld::platform
{
    using Key = SDL_Scancode;

    enum class MouseButton
    {
        Left,
        Middle,
        Right,
        Back,
        Forward,
        Count
    };

    struct ButtonState
    {
        bool down = false;
        bool pressed = false;
        bool released = false;

        void setDown(bool value);
        void beginFrame();
    };

    struct PointerButton : ButtonState
    {
        float pressX = -1.0f;
        float pressY = -1.0f;
    };

    struct Scroll
    {
        float x;
        float y;
        float deltaX;
        float deltaY;
    };

    // One frame of input for a window or an individual playtest.
    struct Input
    {
        std::array<ButtonState, SDL_SCANCODE_COUNT> keys{};
        std::array<PointerButton, static_cast<std::size_t>(MouseButton::Count)> mouseButtons{};

        float mouseX = -1.0f;
        float mouseY = -1.0f;
        float mouseDeltaX = 0.0f;
        float mouseDeltaY = 0.0f;
        float wheelX = 0.0f;
        float wheelY = 0.0f;
        std::vector<Scroll> scrolls;
        std::string text;

        void beginFrame();
        void processEvent(const SDL_Event& event, std::uint32_t windowId);
        void addScroll(Scroll scroll);
        void releaseAll();

        const ButtonState& key(Key value) const
        {
            return keys.at(static_cast<std::size_t>(value));
        }

        const PointerButton& mouseButton(MouseButton value) const
        {
            return mouseButtons.at(static_cast<std::size_t>(value));
        }
    };
}
