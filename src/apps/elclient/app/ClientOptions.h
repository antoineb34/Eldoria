#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace eld::client
{
    struct ClientOptions
    {
        std::string host = "127.0.0.1";
        std::uint16_t port = 43594;

        std::string title = "Eldoria";
        std::filesystem::path cache = "cache";
    };

    ClientOptions parseClientOptions(int argc, char** argv);
}
