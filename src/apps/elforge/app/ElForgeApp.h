#pragma once

#include <filesystem>
#include <string>

#include "explorer/CacheExplorer.h"

namespace eld::elforge {

struct ForgeOptions {
    std::filesystem::path cache = "cache";
    std::filesystem::path project;
    std::string world = "eldoria";
    std::string profile = "oakwatch";
    std::filesystem::path workspace;
    std::filesystem::path observation;
    std::filesystem::path liveSocket;
    std::string revision;
    std::filesystem::path output;
    std::filesystem::path font;
    std::string title = "ElForge";
};

class ElForgeApp {
public:
    explicit ElForgeApp(ForgeOptions options);
    int run();

private:
    ForgeOptions options_;
    std::filesystem::path cache_;
    CacheExplorer explorer_;
};

}
