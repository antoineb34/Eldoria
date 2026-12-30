#include "Window.h"

#include <stdexcept>

namespace eld::platform
{
    Window::Window(const std::string& title, int width, int height, SDL_WindowFlags flags)
    {
        // SDL chooses the native pixel format at window creation. Context
        // creation, version negotiation and presentation belong to the renderer.
        if ((flags & SDL_WINDOW_OPENGL) &&
            (!SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24) ||
             !SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1)))
            throw std::runtime_error(SDL_GetError());

        window_ = SDL_CreateWindow(title.c_str(), width, height, flags);
        if (!window_)
            throw std::runtime_error(SDL_GetError());
    }

    Window::~Window()
    {
        SDL_DestroyWindow(window_);
    }

    void Window::show()
    {
        if (!SDL_ShowWindow(window_))
            throw std::runtime_error(SDL_GetError());
    }

    bool Window::pollEvent(SDL_Event& event) const
    {
        return SDL_PollEvent(&event);
    }

    SDL_WindowID Window::id() const
    {
        return SDL_GetWindowID(window_);
    }

    bool Window::hasKeyboardFocus() const
    {
        return SDL_GetKeyboardFocus() == window_;
    }

    Window::Size Window::drawableSize() const
    {
        Size size{};
        if (!SDL_GetWindowSizeInPixels(native(), &size.width, &size.height))
            throw std::runtime_error(SDL_GetError());
        return size;
    }

    bool Window::minimized() const
    {
        return (SDL_GetWindowFlags(native()) & SDL_WINDOW_MINIMIZED) != 0;
    }
}
