#include "Input.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <utility>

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

        void updateDistance(PointerButton& button, Point position)
        {
            const auto origin = button.pressPosition;
            button.dragDistance = std::max(button.dragDistance,
                std::hypot(position.x - origin.x, position.y - origin.y));
        }
    }

    void Input::beginFrame()
    {
        events_.clear();
        for (auto& key : keyboard_.keys_)
            key.beginFrame();
        for (auto& button : mouse_.buttons_)
        {
            button.beginFrame();
            button.dragDelta = {};
            button.doubleClicked = button.tripleClicked = button.cancelled = false;
        }
        mouse_.delta_ = mouse_.scroll_ = {};
        text_.characters_.clear();
    }

    void Input::releaseAll()
    {
        // Preserve ordered events. A focus loss cancels a drag without committing it.
        for (auto& key : keyboard_.keys_)
            key = {};
        keyboard_.modifiers_ = {};
        for (auto& button : mouse_.buttons_)
        {
            const bool cancelled = button.down || button.cancelled;
            button = {};
            button.cancelled = cancelled;
        }
        mouse_.position_ = {-1, -1};
        mouse_.delta_ = mouse_.scroll_ = {};
        text_ = {};
    }

    void Input::handleEvent(const SDL_Event& event, std::uint32_t windowId)
    {
        const auto record = [&](auto value)
        {
            events_.push_back({event.common.timestamp, keyboard_.modifiers_, std::move(value)});
        };

        switch (event.type)
        {
            case SDL_EVENT_WINDOW_FOCUS_LOST:
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
            case SDL_EVENT_WINDOW_MINIMIZED:
            case SDL_EVENT_WINDOW_RESTORED:
            case SDL_EVENT_WINDOW_MOUSE_ENTER:
            case SDL_EVENT_WINDOW_MOUSE_LEAVE:
                if (event.window.windowID != windowId)
                    return;
                switch (event.type)
                {
                    case SDL_EVENT_WINDOW_FOCUS_LOST:
                        record(WindowEvent::FocusLost);
                        releaseAll();
                        break;
                    case SDL_EVENT_WINDOW_FOCUS_GAINED:
                        record(WindowEvent::FocusGained);
                        break;
                    case SDL_EVENT_WINDOW_MINIMIZED:
                        record(WindowEvent::Minimized);
                        mouse_.inside_ = false;
                        releaseAll();
                        break;
                    case SDL_EVENT_WINDOW_RESTORED:
                        record(WindowEvent::Restored);
                        break;
                    case SDL_EVENT_WINDOW_MOUSE_ENTER:
                        mouse_.inside_ = true;
                        record(WindowEvent::Enter);
                        break;
                    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
                        mouse_.inside_ = false;
                        record(WindowEvent::Leave);
                        break;
                }
                break;

            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP:
            {
                const auto& key = event.key;
                if (key.windowID != windowId)
                    return;
                keyboard_.modifiers_ = {key.mod};
                const bool down = event.type == SDL_EVENT_KEY_DOWN;
                const auto index = static_cast<std::size_t>(key.scancode);
                if (index > 0 && index < keyboard_.keys_.size())
                {
                    auto& state = keyboard_.keys_[index];
                    if (down && key.repeat)
                    {
                        state.down = true;
                        state.repeated = true;
                    }
                    else
                        state.setDown(down);
                }
                record(KeyEvent{static_cast<Key>(key.scancode), key.key, down, key.repeat});
                break;
            }

            case SDL_EVENT_TEXT_EDITING:
                if (event.edit.windowID == windowId)
                {
                    text_.composition_ = {event.edit.text ? event.edit.text : "",
                                          event.edit.start, event.edit.length};
                    record(text_.composition_);
                }
                break;

            case SDL_EVENT_TEXT_INPUT:
                if (event.text.windowID == windowId && event.text.text)
                {
                    text_.composition_ = {};
                    text_.characters_ += event.text.text;
                    record(TextCommit{event.text.text});
                }
                break;

            case SDL_EVENT_MOUSE_MOTION:
            {
                if (event.motion.windowID != windowId)
                    return;
                const Point delta{event.motion.xrel, event.motion.yrel};
                mouse_.position_ = {event.motion.x, event.motion.y};
                mouse_.delta_.add(delta);
                for (auto& button : mouse_.buttons_)
                {
                    if (!button.down)
                        continue;
                    button.dragDelta.add(delta);
                    updateDistance(button, mouse_.position_);
                }
                record(Motion{mouse_.position_, delta});
                break;
            }

            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP:
            {
                if (event.button.windowID != windowId)
                    return;
                const auto button = mouseButtonFor(event.button.button);
                if (button == MouseButton::Count)
                    return;
                const bool down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                const auto clicks = event.button.clicks;
                mouse_.position_ = {event.button.x, event.button.y};
                auto& state = mouse_.buttons_[static_cast<std::size_t>(button)];
                if (down)
                {
                    state.pressPosition = mouse_.position_;
                    state.dragDistance = 0;
                    state.doubleClicked |= clicks == 2;
                    state.tripleClicked |= clicks == 3;
                }
                else
                {
                    state.releasePosition = mouse_.position_;
                    if (state.down)
                        updateDistance(state, mouse_.position_);
                }
                state.setDown(down);
                record(PointerEvent{button, mouse_.position_, down, clicks});
                break;
            }

            case SDL_EVENT_MOUSE_WHEEL:
            {
                if (event.wheel.windowID != windowId)
                    return;
                const float sign = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f;
                const Point delta{event.wheel.x * sign, event.wheel.y * sign};
                mouse_.position_ = {event.wheel.mouse_x, event.wheel.mouse_y};
                mouse_.scroll_.add(delta);
                record(Scroll{mouse_.position_, delta});
                break;
            }

            case SDL_EVENT_DROP_BEGIN:
            case SDL_EVENT_DROP_POSITION:
            case SDL_EVENT_DROP_FILE:
            case SDL_EVENT_DROP_TEXT:
            case SDL_EVENT_DROP_COMPLETE:
            {
                if (event.drop.windowID != windowId)
                    return;
                Drop::Kind kind = Drop::Kind::Begin;
                switch (event.type)
                {
                    case SDL_EVENT_DROP_POSITION: kind = Drop::Kind::Position; break;
                    case SDL_EVENT_DROP_FILE: kind = Drop::Kind::File; break;
                    case SDL_EVENT_DROP_TEXT: kind = Drop::Kind::Text; break;
                    case SDL_EVENT_DROP_COMPLETE: kind = Drop::Kind::Complete; break;
                }
                const Point position = kind == Drop::Kind::Begin
                    ? Point{-1, -1} : Point{event.drop.x, event.drop.y};
                record(Drop{kind, position, event.drop.data ? event.drop.data : ""});
                break;
            }
        }
    }
}
