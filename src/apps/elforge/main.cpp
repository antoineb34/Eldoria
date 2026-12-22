#include "app/ElForgeApp.h"
#include "apps/content/ProjectContent.h"
#include "live/LiveConnection.h"

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace {

eld::elforge::ForgeOptions options(int argc, char** argv) {
    eld::elforge::ForgeOptions result;
    std::filesystem::path checkpoint;
    bool explicitBuilder = false;
    result.project = eld::app::content::defaultDirectory();
    if (const auto* font = std::getenv("ELDORIA_UI_FONT")) result.font = font;
    if (const auto* observe = std::getenv("ELDORIA_FORGE_OBSERVE_CHECKPOINT")) checkpoint = observe;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        const auto value = [&]() -> std::string_view {
            if (++i == argc) throw std::invalid_argument("Missing value for " + std::string(arg));
            return argv[i];
        };
        if (arg == "--cache") result.cache = value();
        else if (arg == "--project") result.project = value();
        else if (arg == "--world") result.world = value();
        else if (arg == "--world-builder") {
            result.worldBuilder = value();
            explicitBuilder = true;
        }
        else if (arg == "--profile") result.profile = value();
        else if (arg == "--workspace") result.workspace = value();
        else if (arg == "--observe") checkpoint = value();
        else if (arg == "--watch-checkpoint" || arg == "--watch-recipe") {
            using Kind = eld::elforge::ObservationSource::Kind;
            const auto name = std::string(value());
            const auto file = std::filesystem::path(value());
            if (name.empty() || name.size() > 96 || file.empty())
                throw std::invalid_argument("Observation sources require a name of 1–96 characters and a file path");
            result.observationSources.push_back({arg == "--watch-checkpoint" ? Kind::Checkpoint : Kind::Recipe,name,file});
        }
        else if (arg == "--host-authoring")
            result.authoringState = value();
        else if (arg == "--live") result.liveSocket = eld::forge::liveSocketPath();
        else if (arg == "--live-socket") result.liveSocket = value();
        else if (arg == "--revision") result.revision = value();
        else if (arg == "--output") result.output = value();
        else if (arg == "--font") result.font = value();
        else if (arg == "--title") result.title = value();
        else throw std::invalid_argument("Unknown option " + std::string(arg));
    }
    if (explicitBuilder && result.authoringState.empty())
        throw std::invalid_argument("--world-builder requires --host-authoring");
    if (!result.authoringState.empty()) {
        result.authoringState =
            std::filesystem::absolute(result.authoringState);

        if (result.liveSocket.empty())
            result.liveSocket =
                result.authoringState / "forge.sock";
    }

    if (!result.revision.empty() && result.workspace.empty()) throw std::invalid_argument("--revision requires --workspace");
    if (!checkpoint.empty())
        result.observationSources.insert(result.observationSources.begin(),
            {eld::elforge::ObservationSource::Kind::Checkpoint,"World checkpoint",std::move(checkpoint)});
    if (result.observationSources.size() > 8) throw std::invalid_argument("Live Studio supports up to eight sources");
    return result;
}

}

int main(int argc, char** argv) {
    try {
        return eld::elforge::ElForgeApp(options(argc, argv)).run();
    } catch (const std::exception& error) {
        std::cerr << "ElForge: " << error.what() << '\n'
                  << "Usage: elforge [--cache DIR] [--project DIR] [--world NAME] [--profile NAME] "
                     "[--workspace DIR [--revision NAME]] [--observe FILE] [--watch-checkpoint NAME FILE] "
                     "[--watch-recipe NAME FILE] [--host-authoring DIR [--world-builder NAME]] [--live | --live-socket PATH] [--output DIR] [--font FILE] [--title TITLE]\n";
        return 1;
    }
}
