#include "Window.h"

#include <SDL3/SDL.h>
#include <stdexcept>

namespace eld::host
{
    Window::Window(const std::string& title)
        : context_(title.c_str(), 1280, 720)
    {
        if (!context_.valid())
        {
            throw std::runtime_error("Failed to create window");
        }
    }

    Window::Size Window::drawableSize() const
    {
        Size size{};

        if (!SDL_GetWindowSizeInPixels(
                context_.window(),
                &size.width,
                &size.height))
        {
            throw std::runtime_error(SDL_GetError());
        }

        return size;
    }

    bool Window::processEvents()
    {
        input_.beginFrame();

        const auto windowId =
            SDL_GetWindowID(context_.window());

        SDL_Event event;

        while (SDL_PollEvent(&event))
        {
            switch (event.type)
            {
                case SDL_EVENT_QUIT:
                    return false;

                case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                    if (event.window.windowID == windowId)
                    {
                        return false;
                    }
                    break;

                case SDL_EVENT_WINDOW_FOCUS_LOST:
                    if (event.window.windowID == windowId)
                    {
                        input_.releaseAll();
                    }
                    break;

                case SDL_EVENT_KEY_DOWN:
                case SDL_EVENT_KEY_UP:
                {
                    if (event.key.windowID != windowId)
                    {
                        break;
                    }

                    const auto index = static_cast<std::size_t>(
                        event.key.scancode);

                    if (index < input_.keys.size())
                    {
                        input_.keys[index].setDown(
                            event.type == SDL_EVENT_KEY_DOWN);
                    }

                    break;
                }

                case SDL_EVENT_MOUSE_MOTION:
                {
                    if (event.motion.windowID == windowId)
                    {
                        input_.mouseX = event.motion.x;
                        input_.mouseY = event.motion.y;
                        input_.mouseDeltaX += event.motion.xrel;
                        input_.mouseDeltaY += event.motion.yrel;
                    }

                    break;
                }

                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                case SDL_EVENT_MOUSE_BUTTON_UP:
                {
                    if (event.button.windowID != windowId)
                    {
                        break;
                    }

                    input_.mouseX = event.button.x;
                    input_.mouseY = event.button.y;

                    MouseButton button;

                    switch (event.button.button)
                    {
                        case SDL_BUTTON_LEFT:
                            button = MouseButton::Left;
                            break;
                        case SDL_BUTTON_MIDDLE:
                            button = MouseButton::Middle;
                            break;
                        case SDL_BUTTON_RIGHT:
                            button = MouseButton::Right;
                            break;
                        case SDL_BUTTON_X1:
                            button = MouseButton::Back;
                            break;
                        case SDL_BUTTON_X2:
                            button = MouseButton::Forward;
                            break;
                        default:
                            continue;
                    }

                    input_.mouseButtons[
                        static_cast<std::size_t>(button)
                    ].setDown(
                        event.type == SDL_EVENT_MOUSE_BUTTON_DOWN);

                    break;
                }

                case SDL_EVENT_MOUSE_WHEEL:
                {
                    if (event.wheel.windowID == windowId)
                    {
                        const float direction =
                            event.wheel.direction ==
                                SDL_MOUSEWHEEL_FLIPPED
                            ? -1.0f : 1.0f;

                        input_.wheelX += event.wheel.x * direction;
                        input_.wheelY += event.wheel.y * direction;
                    }

                    break;
                }

                case SDL_EVENT_TEXT_INPUT:
                    if (event.text.windowID == windowId)
                    {
                        input_.text += event.text.text;
                    }
                    break;
            }
        }

        return true;
    }

    void Window::present()
    {
        if (!SDL_GL_SwapWindow(context_.window()))
        {
            throw std::runtime_error(
                "Failed to present frame: " +
                std::string(SDL_GetError()));
        }
    }
}
