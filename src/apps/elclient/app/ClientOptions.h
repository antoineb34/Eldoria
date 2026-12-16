#pragma once

#include "world/Position.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace eld::client {

struct ClientOptions {
    std::uint16_t port = 43594;
    bool allowOffline = true;
    bool offline = false;
    bool logRegions = true;
    std::string title = "Eldoria";
    std::filesystem::path cache = "cache";
    std::filesystem::path project;
    std::string world = "eldoria";
    std::string profile = "oakwatch";
    std::filesystem::path workspace;
    std::filesystem::path captures;
    std::string revision;
    std::filesystem::path registration;
    std::optional<world::TilePosition> spawn;
};

ClientOptions parseClientOptions(int argc, char** argv);

}
