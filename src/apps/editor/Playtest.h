#pragma once

#include "Viewport.h"
#include "host/input/InputState.h"
#include "runtime/Runtime.h"
#include "runtime/session/OfflineSession.h"

namespace eld::app::editor
{
    class Playtest
    {
    public:
        Playtest(asset::Assets& assets, world::TilePosition spawn);
        void draw(float deltaTime);
        void releaseInput();

    private:
        void collectInput(int width, int height);

        runtime::OfflineSession session_;
        runtime::Runtime runtime_;
        Viewport viewport_;
        host::InputState input_;
    };
}
