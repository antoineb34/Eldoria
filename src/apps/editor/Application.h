#pragma once

#include "host/Host.h"
#include "ui/UI.h"

namespace eld::app::editor
{
    struct Options;

    class Application
    {
    public:
        explicit Application(const Options& options);

        int run();

    private:
        Host host_;
        ui::UI ui_;
    };
}
