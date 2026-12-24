#pragma once

#include <filesystem>

namespace eld::app::editor
{
    struct Options
    {
        std::filesystem::path cache = "cache";
        bool help = false;
    };

    Options parseOptions(int argc, char** argv);
}
