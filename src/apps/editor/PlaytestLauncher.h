#pragma once

#include <memory>

namespace eld::asset { class Assets; }
namespace eld::render { class Renderer; }

namespace eld::app::editor
{
    class Workspace;

    // The launch fields persist when the user switches or closes tabs.
    class PlaytestLauncher
    {
    public:
        std::unique_ptr<Workspace> draw(asset::Assets& assets, render::Renderer& renderer);

    private:
        char x_[16]{};
        char y_[16]{};
        int plane_ = 0;
        unsigned nextId_ = 1;
    };
}
