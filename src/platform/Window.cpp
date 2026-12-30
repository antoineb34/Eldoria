#include "Window.h"

#include <stdexcept>

namespace eld::platform
{
    namespace
    {
        SDL_WindowFlags windowFlags(Window::Mode mode)
        {
            switch (mode)
            {
                case Window::Mode::Desktop:
                    return SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
                case Window::Mode::Offscreen:
                    return SDL_WINDOW_HIDDEN;
            }
            throw std::invalid_argument("Unsupported window mode");
        }

        SDL_WindowFlags graphicsFlags(GraphicsApi api)
        {
            switch (api)
            {
                case GraphicsApi::OpenGL:
                    return SDL_WINDOW_OPENGL;
            }
            throw std::invalid_argument("Unsupported window graphics API");
        }
    }

    Window::Window(const std::string& title, int width, int height,
                   GraphicsApi api, Mode mode)
    {
        const auto flags = windowFlags(mode) | graphicsFlags(api);

        if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
            throw std::runtime_error(SDL_GetError());

        try
        {
            // SDL chooses the pixel format at creation. Renderer owns the context.
            if (api == GraphicsApi::OpenGL &&
                (!SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24) ||
                 !SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1)))
                throw std::runtime_error(SDL_GetError());

            window_.reset(SDL_CreateWindow(title.c_str(), width, height, flags));
            if (!window_)
                throw std::runtime_error(SDL_GetError());
        }
        catch (...)
        {
            // No native handle was acquired, so its deleter cannot release video.
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
            throw;
        }
    }

    void Window::destroy(SDL_Window* window) noexcept
    {
        SDL_DestroyWindow(window);
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }

    void Window::show()
    {
        if (!SDL_ShowWindow(native()))
            throw std::runtime_error(SDL_GetError());
    }

    SDL_WindowID Window::id() const
    {
        return SDL_GetWindowID(native());
    }

    bool Window::hasKeyboardFocus() const
    {
        return SDL_GetKeyboardFocus() == native();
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
