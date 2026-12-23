#pragma once

#include <SDL3/SDL_scancode.h>

#include <array>
#include <cstddef>
#include <string>

namespace eld::host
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

        void setDown(bool value)
        {
            if (down == value)
            {
                return;
            }

            down = value;

            if (down)
            {
                pressed = true;
            }
            else
            {
                released = true;
            }
        }

        void beginFrame()
        {
            pressed = false;
            released = false;
        }
    };

    struct InputState
    {
        std::array<
            ButtonState,
            SDL_SCANCODE_COUNT
        > keys{};

        std::array<
            ButtonState,
            static_cast<std::size_t>(MouseButton::Count)
        > mouseButtons{};

        float mouseX = 0.0f;
        float mouseY = 0.0f;

        float mouseDeltaX = 0.0f;
        float mouseDeltaY = 0.0f;

        float wheelX = 0.0f;
        float wheelY = 0.0f;

        std::string text;

        void beginFrame()
        {
            for (auto& key : keys)
            {
                key.beginFrame();
            }

            for (auto& button : mouseButtons)
            {
                button.beginFrame();
            }

            mouseDeltaX = 0.0f;
            mouseDeltaY = 0.0f;
            wheelX = 0.0f;
            wheelY = 0.0f;

            text.clear();
        }

        void releaseAll()
        {
            for (auto& key : keys)
            {
                key.setDown(false);
            }

            for (auto& button : mouseButtons)
            {
                button.setDown(false);
            }
        }

        const ButtonState& key(Key value) const
        {
            return keys.at(static_cast<std::size_t>(value));
        }

        const ButtonState& mouseButton(MouseButton value) const
        {
            return mouseButtons.at(static_cast<std::size_t>(value));
        }
    };
}
