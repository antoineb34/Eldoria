#pragma once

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

        // A platform::Video instance must outlive the window.
        Window(const std::string& title, int width, int height, SDL_WindowFlags flags = 0);
        ~Window();

        Window(const Window&) = delete;
        Window& operator=(const Window&) = delete;

        bool processEvents(Input& input, EventHandler onEvent = nullptr);
        Size drawableSize() const;
        bool minimized() const;
        void show();

        SDL_Window* native() const { return window_; }

    private:
        SDL_Window* window_;
    };
}
