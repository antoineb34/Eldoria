#include "Context.h"
#include "platform/Window.h"

#include <glad/gl.h>

#include <stdexcept>
#include <string>
#include <utility>

namespace eld::render::opengl
{
    bool Context::ensureLoaded()
    {
        return loadFunctions(false);
    }

    bool Context::loadFunctions(bool newContext)
    {
        auto* window = SDL_GL_GetCurrentWindow();
        const auto context = SDL_GL_GetCurrentContext();
        if (!window || !context)
            return false;

        // A new context can reuse an old address on the same native window.
        // Reload GLAD on creation and context switches, and reuse it across tabs.
        static SDL_GLContext loadedContext = nullptr;
        constexpr auto key = "eldoria.opengl.context";
        const auto properties = SDL_GetWindowProperties(window);
        if (!properties)
            return false;
        if (!newContext && loadedContext == context &&
            SDL_GetPointerProperty(properties, key, nullptr) == context)
            return true;

        loadedContext = nullptr;
        if (!gladLoadGL(reinterpret_cast<GLADloadfunc>(SDL_GL_GetProcAddress)) ||
            !GLAD_GL_VERSION_3_3 || !SDL_SetPointerProperty(properties, key, context))
            return false;

        loadedContext = context;
        return true;
    }

    Context::Context(platform::Window& window) : window_(window)
    {
        try
        {
            open(4, 5);
        }
        catch (const std::runtime_error& preferred)
        {
            try
            {
                open(3, 3);
            }
            catch (const std::runtime_error& fallback)
            {
                throw std::runtime_error(std::string("OpenGL 4.5 Core failed: ") + preferred.what() +
                                         "\nOpenGL 3.3 Core failed: " + fallback.what());
            }
        }
    }

    void Context::open(int major, int minor)
    {
        if (!SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, major) ||
            !SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, minor) ||
            !SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE))
            throw std::runtime_error(SDL_GetError());

        // A failed attempt releases only the candidate context. The same
        // application window remains available for the fallback.
        Handle context(SDL_GL_CreateContext(window_.native()), &SDL_GL_DestroyContext);
        if (!context || !SDL_GL_MakeCurrent(window_.native(), context.get()))
            throw std::runtime_error(SDL_GetError());
        if (!loadFunctions(true))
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
        handle_ = std::move(context);
    }

    bool Context::makeCurrent() const
    {
        if (!SDL_GL_MakeCurrent(window_.native(), native()))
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
        if (!SDL_GL_SwapWindow(window_.native()))
            throw std::runtime_error("Failed to present frame: " + std::string(SDL_GetError()));
    }
}
