#include <charconv>
#include <iostream>
#include <string_view>

#include "app/ElServerApp.h"

int main(int argc, char** argv)
{
    std::uint16_t port = 43594;
    bool demo = false;
    bool melee = false;
    bool skilling = false;
    bool combined = false;
    for (int index = 1; index < argc; ++index) {
        const std::string_view arg(argv[index]);
        if (arg == "--port" && index + 1 < argc) {
            const std::string_view value(argv[++index]);
            const auto end = value.data() + value.size();
            const auto [parsed, error] = std::from_chars(value.data(), end, port);
            if (error != std::errc{} || parsed != end) {
                std::cerr << "ElServer: invalid port\n";
                return 1;
            }
        } else if (arg == "--demo") {
            demo = true;
        } else if (arg == "--combined-review") {
            combined = true;
        } else if (arg == "--skilling-draft") {
            skilling = true;
        } else if (arg == "--melee") {
            melee = true;
        } else {
            std::cerr << "Usage: elserver [--port PORT] [--demo] [--melee | --skilling-draft | --combined-review]\n";
            return 1;
        }
    }

    if ((skilling && (demo || melee)) || (combined && (demo || melee || skilling))) {
        std::cerr << "ElServer: Select only one content profile for a private skilling or combined review\n";
        return 1;
    }
    return eld::elserver::ElServerApp{}.run(port, demo, melee, skilling, combined);
}
