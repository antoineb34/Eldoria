#pragma once

#include "backend/SDL3.h"
#include "backend/OpenGL.h"

#include <memory>

struct ImGuiContext;
namespace eld::render { class Renderer; class RenderTarget; }

namespace eld::ui
{
    // The host keeps the window and its current OpenGL context alive.
    class UI
    {
    public:
        UI(const platform::Window& window, const render::Renderer& renderer);

        UI(const UI&) = delete;
        UI& operator=(const UI&) = delete;

        void handleEvent(const SDL_Event& event);
        bool beginFrame();
        float deltaTime() const;
        // Keep the offscreen target alive and unchanged through render().
        void image(const render::RenderTarget& target, float width, float height);
        void render();

    private:
        // Both backends shut down before the ImGui context is destroyed.
        std::unique_ptr<ImGuiContext, void (*)(ImGuiContext*)> context_;
        backend::SDL3 platform_;
        backend::OpenGL graphics_;
    };
}
