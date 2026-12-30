#pragma once

#include "GraphicsApi.h"

#include <SDL3/SDL.h>

#include <memory>
#include <string>

namespace eld::platform
{
    class Window
    {
    public:
        enum class Mode { Desktop, Offscreen };

        struct Size
        {
            int width;
            int height;
        };

        Window(const std::string& title, int width, int height,
               GraphicsApi api, Mode mode = Mode::Desktop);

        Window(const Window&) = delete;
        Window& operator=(const Window&) = delete;

        void show();
        SDL_WindowID id() const;
        Size drawableSize() const;
        bool hasKeyboardFocus() const;
        bool minimized() const;

        SDL_Window* native() const { return window_.get(); }

    private:
        static void destroy(SDL_Window* window) noexcept;
        std::unique_ptr<SDL_Window, decltype(&destroy)> window_{nullptr, &destroy};
    };
}
