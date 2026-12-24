#include "Input.h"

#include <SDL3/SDL.h>

namespace eld::platform
{
    namespace
    {
        MouseButton mouseButtonFor(std::uint8_t button)
        {
            switch (button)
            {
                case SDL_BUTTON_LEFT:   return MouseButton::Left;
                case SDL_BUTTON_MIDDLE: return MouseButton::Middle;
                case SDL_BUTTON_RIGHT:  return MouseButton::Right;
                case SDL_BUTTON_X1:     return MouseButton::Back;
                case SDL_BUTTON_X2:     return MouseButton::Forward;
                default:                return MouseButton::Count;
            }
        }
    }

    void ButtonState::setDown(bool value)
    {
        if (down == value)
            return;

        down = value;
        if (down)
            pressed = true;
        else
            released = true;
    }

    void ButtonState::beginFrame()
    {
        pressed = false;
        released = false;
    }

    void Input::beginFrame()
    {
        for (auto& key : keys)
            key.beginFrame();
        for (auto& button : mouseButtons)
            button.beginFrame();

        mouseDeltaX = mouseDeltaY = 0.0f;
        wheelX = wheelY = 0.0f;
        scrolls.clear();
        text.clear();
    }

    void Input::releaseAll()
    {
        // Cancel pending presses and motion on focus loss, even mid-frame.
        for (auto& key : keys)
        {
            key.pressed = false;
            key.setDown(false);
        }
        for (auto& button : mouseButtons)
        {
            button.pressed = false;
            button.setDown(false);
        }
        mouseX = mouseY = -1.0f;
        mouseDeltaX = mouseDeltaY = 0.0f;
        wheelX = wheelY = 0.0f;
        scrolls.clear();
        text.clear();
    }

    void Input::addScroll(Scroll scroll)
    {
        scrolls.push_back(scroll);
        wheelX += scroll.deltaX;
        wheelY += scroll.deltaY;
    }

    void Input::processEvent(const SDL_Event& event, std::uint32_t windowId)
    {
        switch (event.type)
        {
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                if (event.window.windowID == windowId)
                    releaseAll();
                break;

            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP:
            {
                const auto index = static_cast<std::size_t>(event.key.scancode);
                if (event.key.windowID == windowId && !event.key.repeat && index < keys.size())
                    keys[index].setDown(event.type == SDL_EVENT_KEY_DOWN);
                break;
            }

            case SDL_EVENT_TEXT_INPUT:
                if (event.text.windowID == windowId && event.text.text)
                    text += event.text.text;
                break;

            case SDL_EVENT_MOUSE_MOTION:
                if (event.motion.windowID == windowId)
                {
                    mouseX = event.motion.x;
                    mouseY = event.motion.y;
                    mouseDeltaX += event.motion.xrel;
                    mouseDeltaY += event.motion.yrel;
                }
                break;

            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP:
            {
                if (event.button.windowID != windowId)
                    break;
                mouseX = event.button.x;
                mouseY = event.button.y;
                const auto button = mouseButtonFor(event.button.button);
                if (button == MouseButton::Count)
                    break;

                auto& state = mouseButtons[static_cast<std::size_t>(button)];
                if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
                {
                    state.pressX = mouseX;
                    state.pressY = mouseY;
                }
                state.setDown(event.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
                break;
            }

            case SDL_EVENT_MOUSE_WHEEL:
            {
                if (event.wheel.windowID != windowId)
                    break;
                const float direction = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f;
                mouseX = event.wheel.mouse_x;
                mouseY = event.wheel.mouse_y;
                addScroll({mouseX, mouseY, event.wheel.x * direction, event.wheel.y * direction});
                break;
            }
        }
    }
}
