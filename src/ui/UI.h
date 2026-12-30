#pragma once

#include "backend/SDL3.h"
#include "backend/OpenGL.h"

#include <memory>

struct ImGuiContext;

namespace eld::ui
{
    // The host keeps the window and its current OpenGL context alive.
    class UI
    {
    public:
        explicit UI(const platform::Window& window);

        UI(const UI&) = delete;
        UI& operator=(const UI&) = delete;

        static void processEvent(const SDL_Event& event);
        bool beginFrame();
        float deltaTime() const;
        void render();

    private:
        // Both backends shut down before the ImGui context is destroyed.
        std::unique_ptr<ImGuiContext, void (*)(ImGuiContext*)> context_;
        backend::SDL3 platform_;
        backend::OpenGL graphics_;
    };
}
