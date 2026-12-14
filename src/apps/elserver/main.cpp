#include <charconv>
#include <iostream>
#include <string_view>

#include "app/ElServerApp.h"

int main(int argc, char** argv)
{
    std::uint16_t port = 43594;
    bool demo = false;
    bool melee = false;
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
        } else if (arg == "--melee") {
            melee = true;
        } else {
            std::cerr << "Usage: elserver [--port PORT] [--demo] [--melee]\n";
            return 1;
        }
    }

    return eld::elserver::ElServerApp{}.run(port, demo, melee);
}
