#include "Runtime.h"
#include "session/GameplaySession.h"
#include "render/Renderer.h"

namespace eld::runtime
{
    Runtime::Runtime(
        asset::Assets& assets,
        GameplaySession& session,
        render::Renderer& renderer)
        : session_(session),
          renderer_(renderer),
          worldScene_(assets)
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

        renderer_.draw(worldScene_.prepareFrame(camera_));
    }
}
