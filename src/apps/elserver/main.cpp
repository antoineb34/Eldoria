#include <charconv>
#include <iostream>
#include <string_view>

#include "app/ElServerApp.h"

int main(int argc, char** argv)
{
    std::uint16_t port = 43594;
    if (argc == 3 && std::string_view(argv[1]) == "--port") {
        const std::string_view value(argv[2]);
        const auto end = value.data() + value.size();
        const auto [parsed, error] = std::from_chars(value.data(), end, port);
        if (error != std::errc{} || parsed != end) {
            std::cerr << "ElServer: invalid port\n";
            return 1;
        }
    } else if (argc != 1) {
        std::cerr << "Usage: elserver [--port PORT]\n";
        return 1;
    }

    return eld::elserver::ElServerApp{}.run(port);
}
