#include "Window.h"
#include "Input.h"

#include <glad/gl.h>

#include <stdexcept>

namespace eld::platform
{
    bool ensureOpenGLLoaded()
    {
        auto* window = SDL_GL_GetCurrentWindow();
        const auto context = SDL_GL_GetCurrentContext();
        if (!window || !context)
            return false;

        // All playtest tabs share the window's context. SDL owns this property.
        constexpr auto key = "eldoria.opengl.context";
        const auto properties = SDL_GetWindowProperties(window);
        if (!properties)
            return false;
        if (SDL_GetPointerProperty(properties, key, nullptr) == context)
            return true;
        if (!gladLoadGL(reinterpret_cast<GLADloadfunc>(SDL_GL_GetProcAddress)))
            return false;

        return SDL_SetPointerProperty(properties, key, context);
    }

    Window::Window(const std::string& title, int width, int height, bool hidden)
    {
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
            throw std::runtime_error(SDL_GetError());

        try
        {
            if (!SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3) ||
                !SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3) ||
                !SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE) ||
                !SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24) ||
                !SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1))
                throw std::runtime_error(SDL_GetError());

            const auto flags = SDL_WINDOW_OPENGL |
                (hidden ? SDL_WINDOW_HIDDEN : SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
            window_ = SDL_CreateWindow(title.c_str(), width, height, flags);
            if (!window_)
                throw std::runtime_error(SDL_GetError());

            context_ = SDL_GL_CreateContext(window_);
            if (!context_ || !makeCurrent())
                throw std::runtime_error(SDL_GetError());
            if (!ensureOpenGLLoaded())
                throw std::runtime_error("Could not load OpenGL functions for the SDL context");
        }
        catch (...)
        {
            shutdown();
            throw;
        }
    }

    Window::~Window()
    {
        shutdown();
    }

    void Window::shutdown() noexcept
    {
        if (context_)
            SDL_GL_DestroyContext(context_);
        if (window_)
            SDL_DestroyWindow(window_);
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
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

    void Window::clear(float red, float green, float blue) const
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDisable(GL_SCISSOR_TEST);
        glClearColor(red, green, blue, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    }

    void Window::present()
    {
        if (!SDL_GL_SwapWindow(native()))
            throw std::runtime_error("Failed to present frame: " + std::string(SDL_GetError()));
    }
}
