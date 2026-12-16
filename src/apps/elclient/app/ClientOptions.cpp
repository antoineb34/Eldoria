#include "app/ClientOptions.h"

#include "apps/content/ProjectContent.h"

#include <charconv>
#include <stdexcept>
#include <string_view>

namespace eld::client {

ClientOptions parseClientOptions(int argc, char** argv) {
    ClientOptions options;
    options.project = app::content::defaultDirectory();
    bool selected = false;
    const auto profile = [&](std::string_view value) {
        if (selected) throw std::invalid_argument("Select only one content profile");
        options.profile = value;
        selected = true;
    };
    const auto coordinate = [](std::string_view text) {
        int result{};
        const auto end = text.data() + text.size();
        const auto [parsed, error] = std::from_chars(text.data(), end, result);
        if (error != std::errc{} || parsed != end || result < 0 || result >= 16384) {
            throw std::invalid_argument("Invalid spawn tile");
        }
        return result;
    };

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        const auto value = [&]() -> std::string_view {
            if (++i == argc) throw std::invalid_argument("Missing value for " + std::string(arg));
            return argv[i];
        };
        if (arg == "--offline") options.offline = true;
        else if (arg == "--port") {
            const auto text = value();
            const auto end = text.data() + text.size();
            const auto [parsed, error] = std::from_chars(text.data(), end, options.port);
            if (error != std::errc{} || parsed != end || options.port == 0) throw std::invalid_argument("Invalid port");
            options.allowOffline = false;
        } else if (arg == "--combined-review") profile("combined-review");
        else if (arg == "--skilling-draft") profile("skilling-draft");
        else if (arg == "--melee") profile("melee");
        else if (arg == "--profile") profile(value());
        else if (arg == "--title") options.title = value();
        else if (arg == "--cache") options.cache = value();
        else if (arg == "--project") options.project = value();
        else if (arg == "--world") options.world = value();
        else if (arg == "--editor-workspace") options.workspace = value();
        else if (arg == "--authoring-stdio") options.captures = value();
        else if (arg == "--adopt-static-scenery") options.registration = value();
        else if (arg == "--revision") options.revision = value();
        else if (arg == "--spawn") {
            const auto x = coordinate(value());
            const auto y = coordinate(value());
            options.spawn = world::TilePosition{x, y, 0};
        } else if (arg == "--quiet-regions") options.logRegions = false;
        else throw std::invalid_argument("Unknown option " + std::string(arg));
    }
    if ((!options.workspace.empty() && (!options.offline || !options.allowOffline)) ||
        ((!options.revision.empty() || !options.registration.empty()) && options.workspace.empty()) ||
        (options.spawn && !options.offline)) {
        throw std::invalid_argument("The editor workspace and custom spawn require explicit --offline mode");
    }
    if (options.offline && (options.profile == "skilling-draft" || options.profile == "combined-review")) {
        throw std::invalid_argument("The selected compatibility profile requires online mode");
    }
    if (!options.captures.empty() && (!options.offline || options.workspace.empty() || !options.registration.empty())) {
        throw std::invalid_argument("--authoring-stdio requires an offline editor workspace without registration");
    }
    return options;
}

}
