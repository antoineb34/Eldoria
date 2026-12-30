#pragma once

#include "Video.h"

#include <SDL3/SDL.h>

#include <string>

namespace eld::platform
{
    struct Input;

    class Window
    {
    public:
        struct Size
        {
            int width;
            int height;
        };

        using EventHandler = void (*)(const SDL_Event&);

        // Desktop windows start hidden. The application shows them when ready.
        static constexpr SDL_WindowFlags Desktop = SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN |
                                                   SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
        static constexpr SDL_WindowFlags Offscreen = SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN;

        Window(const std::string& title, int width, int height, SDL_WindowFlags flags = Desktop);
        ~Window();

        Window(const Window&) = delete;
        Window& operator=(const Window&) = delete;

        bool processEvents(Input& input, EventHandler onEvent = nullptr);
        Size drawableSize() const;
        bool minimized() const;
        void show();

        SDL_Window* native() const { return window_; }

    private:
        // Keep SDL video alive through SDL_DestroyWindow, including during unwinding.
        Video video_;
        SDL_Window* window_ = nullptr;
    };
}
