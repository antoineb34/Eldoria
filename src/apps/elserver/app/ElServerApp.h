#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace eld::elserver {

struct ServerOptions {
    std::uint16_t port = 43594;
    bool demo = false;
    bool logRegions = true;
    std::filesystem::path cache = "cache";
    std::filesystem::path project;
    std::string world = "eldoria";
    std::string profile = "oakwatch";
};

class ElServerApp {
public:
    int run(const ServerOptions& options);
};

}
