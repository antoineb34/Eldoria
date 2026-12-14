#include "Client.h"
#include "../OakwatchWoodcutting.h"

#include <charconv>
#include <iostream>
#include <string>
#include <string_view>

#include "network/ClientSession.h"

int main(int argc, char** argv)
{
    std::uint16_t port = 43594;
    bool allowOffline = true;
    bool offline = false;
    std::string title = "Eldoria";
    for (int index = 1; index < argc; ++index) {
        const std::string_view arg(argv[index]);
        if (arg == "--offline") {
            offline = true;
        } else if (arg == "--port" && index + 1 < argc) {
            const std::string_view value(argv[++index]);
            const auto end = value.data() + value.size();
            const auto [parsed, error] = std::from_chars(value.data(), end, port);
            if (error != std::errc{} || parsed != end || port == 0) {
                std::cerr << "ElClient: invalid port\n";
                return 1;
            }
            allowOffline = false;
        } else if (arg == "--title" && index + 1 < argc) {
            title = argv[++index];
        } else {
            std::cerr << "Usage: elclient [--offline | --port PORT] [--title TITLE]\n";
            return 1;
        }
    }

    eld::client::ClientSession server(eld::app::oakwatch::CompatibilityId);
    if (!offline) {
        try {
            server.connect("127.0.0.1", port);
        } catch (const std::exception& error) {
            std::cerr << "network | connection failed | " << error.what() << '\n';
            if (!allowOffline) {
                return 1;
            }
            server.stop();
            offline = true;
        }
    }

    try {
        eld::client::Client client(server, !offline, title);
        return client.run();
    } catch (const std::exception& error) {
        std::cerr << "ElClient fatal | " << error.what() << '\n';
        return 1;
    }
}
