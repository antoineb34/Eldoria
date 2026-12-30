#include "SDL3.h"
#include "platform/Window.h"

#include <SDL3/SDL.h>
#include <imgui_impl_sdl3.h>
#include <stdexcept>

namespace eld::ui::backend
{
    SDL3::SDL3(const platform::Window& window) : window_(window)
    {
        auto context = SDL_GL_GetCurrentContext();
        if (!context || SDL_GL_GetCurrentWindow() != window_.native())
            throw std::logic_error("The UI window needs a current OpenGL context");

        if (!ImGui_ImplSDL3_InitForOpenGL(window_.native(), context))
            throw std::runtime_error("Could not initialize the ImGui SDL3 backend");
    }

    SDL3::~SDL3()
    {
        ImGui_ImplSDL3_Shutdown();
    }

    void SDL3::processEvent(const SDL_Event& event)
    {
        ImGui_ImplSDL3_ProcessEvent(&event);
    }

    bool SDL3::minimized() const
    {
        return window_.minimized();
    }

    void SDL3::beginFrame()
    {
        ImGui_ImplSDL3_NewFrame();
    }
}
