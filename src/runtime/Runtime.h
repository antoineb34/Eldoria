#pragma once

#include "render/camera/Camera.h"
#include "camera/OrbitCamera.h"
#include "scene/WorldScene.h"

namespace eld::render
{
    class Renderer;
}

namespace eld::platform
{
    struct Input;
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
            GameplaySession& session,
            render::Renderer& renderer
        );

        void frame(
            float deltaTime,
            const platform::Input& input,
            int width,
            int height
        );

    private:
        void render(int width, int height);

        GameplaySession& session_;
        render::Renderer& renderer_;

        WorldScene worldScene_;
        render::Camera camera_;
        OrbitCamera orbitCamera_;
    };
}
