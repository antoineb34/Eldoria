#pragma once

#include "Editor.h"

#include "platform/Window.h"
#include "platform/Input.h"
#include "render/Renderer.h"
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
        platform::Window window_;
        platform::Input input_;
        render::Renderer renderer_;
        ui::UI ui_;

        Editor editor_;
    };
}
