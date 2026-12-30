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
        const render::RenderTarget& target)
    {
        session_.update(deltaTime);

        if (const auto position = session_.playerPosition())
        {
            worldScene_.update(*position);
            orbitCamera_.setTarget(
                worldScene_.focusPoint(*position));
        }

        orbitCamera_.update(camera_, input, deltaTime);
        if (!target.viewport().empty())
            renderer_.draw(worldScene_.prepareFrame(camera_), camera_, target);
    }
}
