#include "Client.h"
#include "GameplaySession.h"
#include "host/Window.h"

#include <chrono>

namespace eld::client
{
    Client::Client(
        host::Window& window,
        asset::Assets& assets,
        GameplaySession& session)
        : window_(window),
          assets_(assets),
          session_(session),
          renderer_(
              eld::render::opengl::OpenGLRenderer::Style::LitWorld)
    {
    }

    int Client::run()
    {
        using Clock = std::chrono::steady_clock;

        auto previousTime = Clock::now();

        while (window_.processEvents())
        {
            const auto currentTime = Clock::now();

            const float deltaTime =
                std::chrono::duration<float>(
                    currentTime - previousTime
                ).count();

            previousTime = currentTime;

            frame(deltaTime, window_.input());

            window_.present();
        }

        return 0;
    }

    void Client::frame(float deltaTime, const host::InputState&)
    {
        session_.update(deltaTime);
        render();
    }

    void Client::render()
    {
        const auto size = window_.drawableSize();

        if (size.width <= 0 || size.height <= 0)
        {
            return;
        }

        eld::render::RenderScene scene;

        scene.camera.viewportWidth = size.width;
        scene.camera.viewportHeight = size.height;

        renderer_.render(scene, {
            .clearColor = {0.1f, 0.2f, 0.3f, 1.0f}
        });
    }
}
