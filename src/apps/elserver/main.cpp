#include "app/ElServerApp.h"
#include "apps/content/ProjectContent.h"

#include <charconv>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

eld::elserver::ServerOptions options(int argc, char** argv) {
    eld::elserver::ServerOptions result;
    result.project = eld::app::content::defaultDirectory();
    bool profileSelected = false;
    const auto profile = [&](std::string_view name) {
        if (profileSelected) throw std::invalid_argument("Select one content profile");
        result.profile = name;
        profileSelected = true;
    };
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        const auto value = [&]() -> std::string_view {
            if (++i == argc) throw std::invalid_argument("Missing value for " + std::string(arg));
            return argv[i];
        };
        if (arg == "--port") {
            const auto text = value();
            const auto end = text.data() + text.size();
            const auto [parsed, error] = std::from_chars(text.data(), end, result.port);
            if (error != std::errc{} || parsed != end) throw std::invalid_argument("Invalid port");
        } else if (arg == "--cache") result.cache = value();
        else if (arg == "--project") result.project = value();
        else if (arg == "--world") result.world = value();
        else if (arg == "--profile") profile(value());
        else if (arg == "--demo") result.demo = true;
        else if (arg == "--combined-review") profile("combined-review");
        else if (arg == "--skilling-draft") profile("skilling-draft");
        else if (arg == "--melee") profile("melee");
        else if (arg == "--quiet-regions") result.logRegions = false;
        else throw std::invalid_argument("Unknown option " + std::string(arg));
    }
    if (result.demo && (result.profile != "oakwatch" && result.profile != "melee")) {
        throw std::invalid_argument("--demo requires an Oakwatch compatibility profile");
    }
    return result;
}

}

int main(int argc, char** argv) {
    try {
        return eld::elserver::ElServerApp{}.run(options(argc, argv));
    } catch (const std::exception& error) {
        std::cerr << "ElServer: " << error.what() << '\n'
                  << "Usage: elserver [--port PORT] [--cache DIR] [--project DIR] [--world NAME] "
                     "[--profile NAME | --melee | --skilling-draft | --combined-review] [--demo] [--quiet-regions]\n";
        return 1;
    }
}
