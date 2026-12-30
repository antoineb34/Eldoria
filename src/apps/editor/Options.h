#pragma once

#include "platform/GraphicsApi.h"

#include <string_view>

namespace eld::app::editor
{
    struct Options
    {
        int width = 1280;
        int height = 800;
        bool help = false;
        platform::GraphicsApi graphicsApi = platform::GraphicsApi::OpenGL;
    };

    Options parseOptions(int argc, char** argv);
    std::string_view usage();
}
