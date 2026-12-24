#include "Context.h"

#include <glad/gl.h>

#include <stdexcept>
#include <string>
#include <utility>

namespace eld::render::opengl
{
    bool Context::ensureLoaded()
    {
        auto* window = SDL_GL_GetCurrentWindow();
        const auto context = SDL_GL_GetCurrentContext();
        if (!window || !context)
            return false;

        // GLAD uses one function table. Reload on a context switch, but reuse
        // it across playtest tabs. The SDL property dies with its window.
        static SDL_GLContext loadedContext = nullptr;
        constexpr auto key = "eldoria.opengl.context";
        const auto properties = SDL_GetWindowProperties(window);
        if (!properties)
            return false;
        if (loadedContext == context && SDL_GetPointerProperty(properties, key, nullptr) == context)
            return true;

        loadedContext = nullptr;
        if (!gladLoadGL(reinterpret_cast<GLADloadfunc>(SDL_GL_GetProcAddress)) ||
            !GLAD_GL_VERSION_3_3 || !SDL_SetPointerProperty(properties, key, context))
            return false;

        loadedContext = context;
        return true;
    }

    Context::Context(const std::string& title, int width, int height, bool hidden)
    {
        SDL_WindowFlags flags = SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN;
        if (!hidden)
            flags |= SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;

        try
        {
            open(title, width, height, flags, 4, 5);
        }
        catch (const std::runtime_error& preferred)
        {
            try
            {
                open(title, width, height, flags, 3, 3);
            }
            catch (const std::runtime_error& fallback)
            {
                throw std::runtime_error(std::string("OpenGL 4.5 Core failed: ") + preferred.what() +
                                         "\nOpenGL 3.3 Core failed: " + fallback.what());
            }
        }

        if (!hidden)
            window_->show();
    }

    void Context::open(const std::string& title, int width, int height, SDL_WindowFlags flags,
                       int major, int minor)
    {
        if (!SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, major) ||
            !SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, minor) ||
            !SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE) ||
            !SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24) ||
            !SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1))
            throw std::runtime_error(SDL_GetError());

        // A failed attempt releases the context before the native window.
        auto window = std::make_unique<platform::Window>(title, width, height, flags);
        Handle context(SDL_GL_CreateContext(window->native()), &SDL_GL_DestroyContext);
        if (!context || !SDL_GL_MakeCurrent(window->native(), context.get()))
            throw std::runtime_error(SDL_GetError());
        if (!ensureLoaded())
            throw std::runtime_error("GLAD could not load OpenGL 3.3 or later");

        GLint actualMajor = 0, actualMinor = 0, profile = 0;
        glGetIntegerv(GL_MAJOR_VERSION, &actualMajor);
        glGetIntegerv(GL_MINOR_VERSION, &actualMinor);
        glGetIntegerv(GL_CONTEXT_PROFILE_MASK, &profile);
        if (!(profile & GL_CONTEXT_CORE_PROFILE_BIT))
            throw std::runtime_error("The driver did not provide a Core profile");
        if (actualMajor < major || (actualMajor == major && actualMinor < minor))
            throw std::runtime_error("The driver provided OpenGL " + std::to_string(actualMajor) +
                                     "." + std::to_string(actualMinor));

        SDL_Log("Eldoria: OpenGL %d.%d Core (requested %d.%d)", actualMajor, actualMinor, major, minor);
        window_ = std::move(window);
        handle_ = std::move(context);
    }

    bool Context::makeCurrent() const
    {
        if (!SDL_GL_MakeCurrent(window_->native(), native()))
            return false;
        if (!ensureLoaded())
            return SDL_SetError("Could not load OpenGL functions for the current context");
        return true;
    }

    bool Context::setSwapInterval(int interval) const
    {
        return SDL_GL_SetSwapInterval(interval);
    }

    void Context::clear(float red, float green, float blue) const
    {
        // Clear the active destination, including a scoped offscreen target.
        glDisable(GL_SCISSOR_TEST);
        glClearColor(red, green, blue, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    }

    void Context::present() const
    {
        if (!SDL_GL_SwapWindow(window_->native()))
            throw std::runtime_error("Failed to present frame: " + std::string(SDL_GetError()));
    }
}
