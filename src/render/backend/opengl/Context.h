#pragma once

#include <SDL3/SDL_video.h>

#include <memory>
#include <type_traits>

namespace eld::platform { class Window; }

namespace eld::render::opengl
{
    class Context
    {
    public:
        explicit Context(platform::Window& window);

        Context(const Context&) = delete;
        Context& operator=(const Context&) = delete;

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

        void open(int major, int minor);
        static bool loadFunctions(bool newContext);

        platform::Window& window_;
        Handle handle_{nullptr, &SDL_GL_DestroyContext};
    };
}
