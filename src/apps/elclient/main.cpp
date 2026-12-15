#include "Client.h"
#include "../OakwatchMelee.h"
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
    bool melee = false;
    bool skilling = false;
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
        } else if (arg == "--skilling-draft") {
            skilling = true;
        } else if (arg == "--melee") {
            melee = true;
        } else if (arg == "--title" && index + 1 < argc) {
            title = argv[++index];
        } else {
            std::cerr << "Usage: elclient [--offline | --port PORT] [--title TITLE] [--melee | --skilling-draft]\n";
            return 1;
        }
    }

    if (skilling && (offline || melee)) {
        std::cerr << "ElClient: --skilling-draft requires its own online profile\n";
        return 1;
    }
    eld::client::ClientSession server(skilling ? eld::protocol::SkillingDraftContentId :
        melee ? eld::app::oakwatch::melee::CompatibilityId : eld::app::oakwatch::CompatibilityId);
    if (!offline) {
        try {
            server.connect("127.0.0.1", port);
        } catch (const std::exception& error) {
            std::cerr << "network | connection failed | " << error.what() << '\n';
            if (!allowOffline || skilling) {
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
