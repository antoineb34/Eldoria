#include "Window.h"
#include "Input.h"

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

    bool Window::processEvents(Input& input, EventHandler onEvent)
    {
        input.beginFrame();
        const auto id = SDL_GetWindowID(native());
        bool running = true;
        SDL_Event event;

        while (SDL_PollEvent(&event))
        {
            if (onEvent)
                onEvent(event);

            if (event.type == SDL_EVENT_QUIT ||
                (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == id))
                running = false;

            input.processEvent(event, id);
        }

        if (SDL_GetKeyboardFocus() != native() || minimized())
            input.releaseAll();

        return running;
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
