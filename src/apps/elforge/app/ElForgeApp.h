#pragma once

#include <filesystem>
#include <string>

#include "explorer/CacheExplorer.h"
#include "observation/ObservationPanel.h"

namespace eld::elforge {

struct ForgeOptions {
    std::filesystem::path cache = "cache";
    std::filesystem::path project;
    std::string world = "eldoria";
    std::string profile = "oakwatch";
    std::filesystem::path workspace;
    std::vector<ObservationSource> observationSources;
    std::filesystem::path liveSocket;
    std::filesystem::path authoringState;
    std::string revision;
    std::filesystem::path output;
    std::filesystem::path font;
    std::string title = "ElForge";
    std::string worldBuilder = "editor";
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
