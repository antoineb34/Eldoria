#include "render/ui/UI.h"

#include "render/backend/opengl/RendererImpl.h"
#include "render/backend/opengl/RenderTargetImpl.h"
#include "platform/Window.h"
#include "platform/ui/Theme.h"

#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl3.h>

#include <stdexcept>

namespace eld::render
{
    UI::UI(platform::Window& window, Renderer& renderer) : window_(window)
    {
        auto& context = renderer.impl_->context;
        if (!context.makeCurrent())
            throw std::runtime_error(SDL_GetError());
        if (SDL_GL_GetCurrentWindow() != window_.native())
            throw std::invalid_argument("UI and renderer must use the same window");
        context.setSwapInterval(1);

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        try
        {
            auto& io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.ConfigWindowsMoveFromTitleBarOnly = true;
            platform::ui::applyTheme();

            platformReady_ = ImGui_ImplSDL3_InitForOpenGL(window_.native(), context.native());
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

    UI::~UI()
    {
        shutdown();
    }

    void UI::shutdown() noexcept
    {
        if (rendererReady_)
            ImGui_ImplOpenGL3_Shutdown();
        if (platformReady_)
            ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
    }

    void UI::processEvent(const SDL_Event& event)
    {
        ImGui_ImplSDL3_ProcessEvent(&event);
    }

    bool UI::beginFrame()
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

    float UI::deltaTime() const
    {
        return ImGui::GetIO().DeltaTime;
    }

    void UI::display(const RenderTarget& target)
    {
        ImGui::GetWindowDrawList()->AddImage(
            static_cast<ImTextureID>(target.impl_->framebuffer.colorTexture()),
            ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), {0, 1}, {1, 0});
    }

    void UI::render()
    {
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    }
}
