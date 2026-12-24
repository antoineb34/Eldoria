#pragma once

#include "platform/Video.h"
#include "platform/Window.h"

#include <memory>
#include <string>
#include <type_traits>

namespace eld::render::opengl
{
    class Context
    {
    public:
        explicit Context(const std::string& title, int width = 1280, int height = 720,
                         bool hidden = false);

        platform::Window& window() const { return *window_; }
        SDL_GLContext native() const { return handle_.get(); }
        bool makeCurrent() const;
        bool setSwapInterval(int interval) const;
        void clear(float red, float green, float blue) const;
        void present() const;

        // Capture tools may provide a current context of their own.
        static bool ensureLoaded();

    private:
        using Handle = std::unique_ptr<std::remove_pointer_t<SDL_GLContext>,
                                       decltype(&SDL_GL_DestroyContext)>;

        void open(const std::string& title, int width, int height, SDL_WindowFlags flags,
                  int major, int minor);

        // Reverse destruction order releases the context before the window and SDL.
        platform::Video video_;
        std::unique_ptr<platform::Window> window_;
        Handle handle_{nullptr, &SDL_GL_DestroyContext};
    };
}
