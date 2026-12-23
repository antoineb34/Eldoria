#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace eld::app::client
{
    struct Options
    {
        std::string host = "127.0.0.1";
        std::uint16_t port = 43594;

        std::string title = "Eldoria";
        std::filesystem::path cache = "cache";
    };

    Options parseOptions(int argc, char** argv);
}
