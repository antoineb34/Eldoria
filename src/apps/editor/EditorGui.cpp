#include "EditorGui.h"

#include "host/imgui/ImGuiTheme.h"
#include "host/sdl/SdlOpenGLContext.h"

#include <glad/gl.h>
#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl3.h>

#include <algorithm>
#include <stdexcept>

namespace eld::app::editor
{
    EditorGui::EditorGui(host::SdlOpenGLContext& host) : host_(host)
    {
        if (!host_.makeCurrent())
            throw std::runtime_error(SDL_GetError());
        host_.setSwapInterval(1);

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        try
        {
            auto& io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.ConfigWindowsMoveFromTitleBarOnly = true;
            host::imgui::applyImGuiTheme();

            platformReady_ = ImGui_ImplSDL3_InitForOpenGL(host_.window(), host_.context());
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

    EditorGui::~EditorGui()
    {
        shutdown();
    }

    void EditorGui::shutdown() noexcept
    {
        if (rendererReady_)
            ImGui_ImplOpenGL3_Shutdown();
        if (platformReady_)
            ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
    }

    bool EditorGui::processEvents()
    {
        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT ||
                (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
                 event.window.windowID == SDL_GetWindowID(host_.window())))
                return false;
        }
        return true;
    }

    bool EditorGui::beginFrame()
    {
        if (SDL_GetWindowFlags(host_.window()) & SDL_WINDOW_MINIMIZED)
        {
            SDL_Delay(16);
            return false;
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        return true;
    }

    float EditorGui::deltaTime() const
    {
        return std::min(ImGui::GetIO().DeltaTime, 0.1f);
    }

    void EditorGui::present()
    {
        ImGui::Render();
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0.08f, 0.09f, 0.11f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        if (!SDL_GL_SwapWindow(host_.window()))
            throw std::runtime_error(SDL_GetError());
    }
}
