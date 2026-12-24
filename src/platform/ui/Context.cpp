#include "Context.h"

#include "Theme.h"
#include "platform/Window.h"

#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl3.h>

#include <stdexcept>

namespace eld::platform::ui
{
    Context::Context(Window& window) : window_(window)
    {
        if (!window_.makeCurrent())
            throw std::runtime_error(SDL_GetError());
        window_.setSwapInterval(1);

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        try
        {
            auto& io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.ConfigWindowsMoveFromTitleBarOnly = true;
            applyTheme();

            platformReady_ = ImGui_ImplSDL3_InitForOpenGL(window_.native(), window_.glContext());
            if (!platformReady_)
                throw std::runtime_error("Could not initialize ImGui for SDL3");

            rendererReady_ = ImGui_ImplOpenGL3_Init("#version 330 core");
            if (!rendererReady_)
                throw std::runtime_error("Could not initialize ImGui for OpenGL");
        }
        catch (...)
        {
            shutdown();
            throw;
        }
    }

    Context::~Context()
    {
        shutdown();
    }

    void Context::shutdown() noexcept
    {
        if (rendererReady_)
            ImGui_ImplOpenGL3_Shutdown();
        if (platformReady_)
            ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
    }

    void Context::processEvent(const SDL_Event& event)
    {
        ImGui_ImplSDL3_ProcessEvent(&event);
    }

    bool Context::beginFrame()
    {
        if (window_.minimized())
        {
            SDL_Delay(16);
            return false;
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        return true;
    }

    float Context::deltaTime() const
    {
        return ImGui::GetIO().DeltaTime;
    }

    void Context::render()
    {
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    }
}
