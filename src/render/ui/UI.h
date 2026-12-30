#pragma once

union SDL_Event;

namespace eld::platform { class Window; }

namespace eld::render
{
    class Renderer;
    class RenderTarget;

    // Keep the renderer alive until all UI resources have been released.
    class UI
    {
    public:
        UI(platform::Window& window, Renderer& renderer);
        ~UI();

        UI(const UI&) = delete;
        UI& operator=(const UI&) = delete;

        static void processEvent(const SDL_Event& event);
        bool beginFrame();
        float deltaTime() const;
        void render();

        // Draw over the last reserved ImGui item. Keep the target alive
        // until UI::render has submitted the draw list.
        static void display(const RenderTarget& target);

    private:
        void shutdown() noexcept;

        platform::Window& window_;
        bool platformReady_ = false;
        bool rendererReady_ = false;
    };
}
