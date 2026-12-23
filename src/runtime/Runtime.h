#pragma once

#include "render/backend/opengl/OpenGLRenderer.h"
#include "render/scene/RenderScene.h"
#include "camera/OrbitCamera.h"
#include "scene/WorldScene.h"

namespace eld::host
{
    struct InputState;
}

namespace eld::asset
{
    class Assets;
}

namespace eld::runtime
{
    class GameplaySession;

    class Runtime
    {
    public:
        Runtime(
            asset::Assets& assets,
            GameplaySession& session
        );

        void frame(
            float deltaTime,
            const host::InputState& input,
            int width,
            int height
        );

    private:
        void render(int width, int height);

        asset::Assets& assets_;
        GameplaySession& session_;

        WorldScene worldScene_;
        eld::render::RenderScene scene_;
        OrbitCamera orbitCamera_;

        eld::render::opengl::OpenGLRenderer renderer_;
    };
}
