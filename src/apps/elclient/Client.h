#pragma once

#include "render/backend/opengl/OpenGLRenderer.h"

namespace eld::host
{
    class Window;
    struct InputState;
}

namespace eld::asset
{
    class Assets;
}

namespace eld::client
{
    class GameplaySession;

    class Client
    {
    public:
        Client(
            host::Window& window,
            asset::Assets& assets,
            GameplaySession& session
        );

        int run();
        void frame(float deltaTime, const host::InputState& input);

    private:
        void render();

        host::Window& window_;
        asset::Assets& assets_;
        GameplaySession& session_;

        eld::render::opengl::OpenGLRenderer renderer_;
    };
}
