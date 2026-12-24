#pragma once

#include "render/backend/opengl/OpenGLRenderer.h"
#include "render/camera/Camera.h"
#include "camera/OrbitCamera.h"
#include "scene/WorldScene.h"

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
            GameplaySession& session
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

        WorldScene worldScene_;
        render::Camera camera_;
        OrbitCamera orbitCamera_;

        eld::render::opengl::OpenGLRenderer renderer_;
    };
}
