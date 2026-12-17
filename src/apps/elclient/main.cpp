#include "app/ClientOptions.h"
#include "Client.h"
#include "network/ClientSession.h"

#include <iostream>

int main(int argc, char** argv) {
    eld::client::ClientOptions options;
    try {
        options = eld::client::parseClientOptions(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << "ElClient: " << error.what() << '\n'
                  << "Usage: elclient [--offline | --port PORT] [--title TITLE] [--cache DIR] "
                     "[--project DIR] [--world NAME] [--profile NAME | --melee | --skilling-draft | --combined-review]\n"
                     "  Offline: [--spawn X Y]\n";
        return 1;
    }

    try {
        auto project = eld::app::content::load(options.project, options.world, options.profile);
        const bool skilling = eld::protocol::hasSkillingContent(project.compatibilityId);
        if (project.skilling.has_value() != skilling) {
            throw std::invalid_argument("Content skilling features do not match its wire compatibility ID");
        }
        eld::client::ClientSession server(project.compatibilityId);
        if (!options.offline) {
            try {
                server.connect("127.0.0.1", options.port);
            } catch (const std::exception& error) {
                std::cerr << "network | connection failed | " << error.what() << '\n';
                if (!options.allowOffline || skilling) return 1;
                server.stop();
                options.offline = true;
            }
        }

        eld::host::SdlOpenGLContext host(
            options.title.c_str(),
            eld::client::ClassicLayout::Width,
            eld::client::ClassicLayout::Height);

        if (!host.valid()) return 1;

        eld::client::Client client(host, server, !options.offline, options.title, std::move(project), {},
                                   options.cache, options.spawn, options.logRegions);
        return client.run();
    } catch (const std::exception& error) {
        std::cerr << "ElClient fatal | " << error.what() << '\n';
        return 1;
    }
}
