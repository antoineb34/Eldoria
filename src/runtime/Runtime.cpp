#include "Runtime.h"
#include "session/GameplaySession.h"

namespace eld::runtime
{
    Runtime::Runtime(
        asset::Assets& assets,
        GameplaySession& session)
        : session_(session),
          worldScene_(assets),
          renderer_(
              eld::render::opengl::OpenGLRenderer::Style::LitWorld)
    {
    }

    void Runtime::frame(
        float deltaTime,
        const platform::Input& input,
        int width,
        int height)
    {
        session_.update(deltaTime);

        if (const auto position = session_.playerPosition())
        {
            worldScene_.update(*position);
            orbitCamera_.setTarget(
                worldScene_.focusPoint(*position));
        }

        orbitCamera_.update(camera_, input, deltaTime);
        render(width, height);
    }

    void Runtime::render(int width, int height)
    {
        if (width <= 0 || height <= 0)
        {
            return;
        }

        camera_.viewportWidth = width;
        camera_.viewportHeight = height;

        renderer_.render(worldScene_.prepareFrame(camera_), {
            .clearColor = {0.1f, 0.2f, 0.3f, 1.0f}
        });
    }
}
