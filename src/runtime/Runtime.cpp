#include "Runtime.h"
#include "session/GameplaySession.h"

namespace eld::runtime
{
    Runtime::Runtime(
        asset::Assets& assets,
        GameplaySession& session)
        : assets_(assets),
          session_(session),
          worldScene_(assets),
          renderer_(
              eld::render::opengl::OpenGLRenderer::Style::LitWorld)
    {
    }

    void Runtime::frame(
        float deltaTime,
        const host::InputState& input,
        int width,
        int height)
    {
        session_.update(deltaTime);

        if (const auto position = session_.playerPosition())
        {
            if (worldScene_.update(*position))
            {
                scene_.objects = worldScene_.objects();
            }

            orbitCamera_.setTarget(
                worldScene_.focusPoint(*position));
        }

        orbitCamera_.update(scene_.camera, input, deltaTime);
        render(width, height);
    }

    void Runtime::render(int width, int height)
    {
        if (width <= 0 || height <= 0)
        {
            return;
        }

        

        scene_.camera.viewportWidth = width;
        scene_.camera.viewportHeight = height;

        renderer_.render(scene_, {
            .clearColor = {0.1f, 0.2f, 0.3f, 1.0f}
        });
    }
}
