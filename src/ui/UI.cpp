#include "UI.h"
#include "Theme.h"
#include "render/Renderer.h"
#include "render/backend/opengl/OpenGLBackend.h"

#include <imgui.h>
#include <stdexcept>

namespace eld::ui
{
    namespace
    {
        ImGuiContext* createContext(const platform::Window& window,
                                    const render::Renderer& renderer)
        {
            if (renderer.graphicsApi() != platform::GraphicsApi::OpenGL)
                throw std::invalid_argument("No ImGui backend for this graphics API");
            if (!renderer.isCurrentFor(window))
                throw std::logic_error("UI requires the renderer's current context on this window");

            // All editor tabs share one ImGui context.
            if (ImGui::GetCurrentContext())
                throw std::logic_error("An ImGui context is already active");

            IMGUI_CHECKVERSION();
            return ImGui::CreateContext();
        }
    }

    UI::UI(const platform::Window& window, const render::Renderer& renderer)
        : context_(createContext(window, renderer), &ImGui::DestroyContext),
          platform_(window)
    {
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.ConfigWindowsMoveFromTitleBarOnly = true;
        applyTheme();
    }

    void UI::handleEvent(const SDL_Event& event)
    {
        platform_.handleEvent(event);
    }

    bool UI::beginFrame()
    {
        if (platform_.minimized())
            return false;

        graphics_.beginFrame();
        platform_.beginFrame();
        ImGui::NewFrame();
        return true;
    }

    float UI::deltaTime() const
    {
        return ImGui::GetIO().DeltaTime;
    }

    void UI::image(const render::RenderTarget& target, float width, float height)
    {
        const auto id = static_cast<ImTextureID>(render::opengl::colorTexture(target));
        ImGui::Image(id, {width, height}, {0, 1}, {1, 0});
    }

    void UI::render()
    {
        ImGui::Render();
        graphics_.draw(ImGui::GetDrawData());
    }
}
