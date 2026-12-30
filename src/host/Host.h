#pragma once

#include "platform/Input.h"
#include "platform/Window.h"
#include "render/Renderer.h"

#include <functional>
#include <string>

namespace eld
{
    // One desktop environment per application. Editor tabs share their host.
    class Host
    {
    public:
        struct Config
        {
            std::string title;
            int width;
            int height;
            platform::GraphicsApi graphicsApi = platform::GraphicsApi::OpenGL;
        };

        using EventHandler = std::function<void(const SDL_Event&)>;

        explicit Host(const Config& config);

        void show();
        // Dispatch synchronously. Return false on quit or close of this window.
        [[nodiscard]] bool processEvents(const EventHandler& onEvent = {});
        void present();

        const platform::Window& window() const { return window_; }
        const platform::Input& input() const { return input_; }
        render::Renderer& renderer() { return renderer_; }

    private:
        // Window owns the SDL video lifetime and outlives the graphics context.
        platform::Window window_;
        platform::Input input_;
        render::Renderer renderer_;
    };
}
