#include "app/ElForgeApp.h"
#include "apps/content/ProjectContent.h"
#include "live/LiveConnection.h"

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

eld::elforge::ForgeOptions options(int argc, char** argv) {
    eld::elforge::ForgeOptions result;
    result.project = eld::app::content::defaultDirectory();
    if (const auto* font = std::getenv("ELDORIA_UI_FONT")) result.font = font;
    if (const auto* observe = std::getenv("ELDORIA_FORGE_OBSERVE_CHECKPOINT")) result.observation = observe;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        const auto value = [&]() -> std::string_view {
            if (++i == argc) throw std::invalid_argument("Missing value for " + std::string(arg));
            return argv[i];
        };
        if (arg == "--cache") result.cache = value();
        else if (arg == "--project") result.project = value();
        else if (arg == "--world") result.world = value();
        else if (arg == "--profile") result.profile = value();
        else if (arg == "--workspace") result.workspace = value();
        else if (arg == "--observe") result.observation = value();
        else if (arg == "--live") result.liveSocket = eld::forge::liveSocketPath();
        else if (arg == "--live-socket") result.liveSocket = value();
        else if (arg == "--revision") result.revision = value();
        else if (arg == "--output") result.output = value();
        else if (arg == "--font") result.font = value();
        else if (arg == "--title") result.title = value();
        else throw std::invalid_argument("Unknown option " + std::string(arg));
    }
    if (!result.revision.empty() && result.workspace.empty()) throw std::invalid_argument("--revision requires --workspace");
    if (!result.liveSocket.empty() && !result.observation.empty()) {
        throw std::invalid_argument("Choose either a live Forge connection or checkpoint observation");
    }
    return result;
}

}

int main(int argc, char** argv) {
    try {
        return eld::elforge::ElForgeApp(options(argc, argv)).run();
    } catch (const std::exception& error) {
        std::cerr << "ElForge: " << error.what() << '\n'
                  << "Usage: elforge [--cache DIR] [--project DIR] [--world NAME] [--profile NAME] "
                     "[--workspace DIR [--revision NAME]] [--observe FILE | --live | --live-socket PATH] "
                     "[--output DIR] [--font FILE] [--title TITLE]\n";
        return 1;
    }
}
