#pragma once

#include <SDL3/SDL.h>

#include <string>

namespace eld::platform
{
    struct Input;

    // Capture tools can also supply their own current OpenGL context.
    bool ensureOpenGLLoaded();

    class Window
    {
    public:
        struct Size
        {
            int width;
            int height;
        };

        using EventHandler = void (*)(const SDL_Event&);

        explicit Window(const std::string& title, int width = 1280, int height = 720,
                        bool hidden = false);
        ~Window();

        Window(const Window&) = delete;
        Window& operator=(const Window&) = delete;

        bool processEvents(Input& input, EventHandler onEvent = nullptr);
        Size drawableSize() const;
        bool minimized() const;
        void clear(float red, float green, float blue) const;
        void present();

        SDL_Window* native() const { return window_; }
        SDL_GLContext glContext() const { return context_; }
        bool makeCurrent() const { return SDL_GL_MakeCurrent(window_, context_); }
        bool setSwapInterval(int interval) const { return SDL_GL_SetSwapInterval(interval); }

    private:
        void shutdown() noexcept;

        SDL_Window* window_ = nullptr;
        SDL_GLContext context_ = nullptr;
    };
}
