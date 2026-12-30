#pragma once

#include "Viewport.h"
#include "Workspace.h"
#include "platform/Input.h"
#include "runtime/Runtime.h"
#include "runtime/session/OfflineSession.h"

namespace eld::app::editor
{
    class PlaytestWorkspace final : public Workspace
    {
    public:
        PlaytestWorkspace(asset::Assets& assets, render::Renderer& renderer,
                          world::TilePosition spawn, unsigned id);

        void draw(float deltaTime, const platform::Input& input) override;
        void releaseInput() override;

    private:
        runtime::OfflineSession session_;
        runtime::Runtime runtime_;
        Viewport viewport_;
        platform::Input input_;
    };
}
