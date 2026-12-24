#pragma once

union SDL_Event;

namespace eld::platform { class Window; }

namespace eld::platform::ui
{
    class Context
    {
    public:
        explicit Context(Window& window);
        ~Context();

        Context(const Context&) = delete;
        Context& operator=(const Context&) = delete;

        static void processEvent(const SDL_Event& event);
        bool beginFrame();
        float deltaTime() const;
        void render();

    private:
        void shutdown() noexcept;

        Window& window_;
        bool platformReady_ = false;
        bool rendererReady_ = false;
    };
}
