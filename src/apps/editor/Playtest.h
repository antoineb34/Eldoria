#pragma once

#include "Viewport.h"
#include "platform/Input.h"
#include "runtime/Runtime.h"
#include "runtime/session/OfflineSession.h"

namespace eld::app::editor
{
    class Playtest
    {
    public:
        Playtest(asset::Assets& assets, render::Renderer& renderer, world::TilePosition spawn);
        void draw(float deltaTime, const platform::Input& input);
        void releaseInput();

    private:
        runtime::OfflineSession session_;
        runtime::Runtime runtime_;
        Viewport viewport_;
        platform::Input input_;
    };
}
