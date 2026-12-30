#pragma once

union SDL_Event;

namespace eld::platform { class Window; }

namespace eld::ui::backend
{
    class SDL3
    {
    public:
        explicit SDL3(const platform::Window& window);
        ~SDL3();

        SDL3(const SDL3&) = delete;
        SDL3& operator=(const SDL3&) = delete;

        static void processEvent(const SDL_Event& event);
        bool minimized() const;
        void beginFrame();

    private:
        const platform::Window& window_;
    };
}
