#pragma once

#include "Playtest.h"

#include <memory>
#include <string>
#include <vector>

namespace eld::app::editor
{
    class Workspace
    {
    public:
        explicit Workspace(asset::Assets& assets);
        void draw(float deltaTime, const platform::Input& input);

    private:
        struct Tab
        {
            std::string title;
            std::unique_ptr<Playtest> playtest;
            bool open = true;
        };

        void drawToolbar();
        void openPlaytest();
        void drawTabs(float deltaTime, const platform::Input& input);

        asset::Assets& assets_;
        std::vector<Tab> tabs_;
        unsigned nextId_ = 1;
        char x_[16]{};
        char y_[16]{};
        int plane_ = 0;
        std::string error_;
    };
}
