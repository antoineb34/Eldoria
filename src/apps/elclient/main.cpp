#include "app/ClientOptions.h"
#include "AuthoringStdio.h"
#include "Client.h"
#include "network/ClientSession.h"

#include <fstream>
#include <iostream>

int main(int argc, char** argv) {
    eld::client::ClientOptions options;
    try {
        options = eld::client::parseClientOptions(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << "ElClient: " << error.what() << '\n'
                  << "Usage: elclient [--offline | --port PORT] [--title TITLE] [--cache DIR] "
                     "[--project DIR] [--world NAME] [--profile NAME | --melee | --skilling-draft | --combined-review]\n"
                     "  Offline: [--spawn X Y] [--editor-workspace DIR [--revision NAME] [--authoring-stdio CAPTURE_DIR]]\n"
                     "  Static registration: --adopt-static-scenery STAGE (offline workspace)\n";
        return 1;
    }

    try {
        // Keep stdout reserved for the explicitly selected authoring protocol.
        std::ostream authoringOutput(std::cout.rdbuf());
        std::optional<eld::client::AuthoringStdio> authoring;
        if (!options.captures.empty()) {
            authoring.emplace(authoringOutput, options.workspace, options.captures);
            std::cout.rdbuf(std::cerr.rdbuf());
        }
        std::optional<eld::forge::WorldRevisions> workspace;
        if (!options.workspace.empty()) {
            workspace.emplace(options.workspace, options.cache, options.revision);
            if (!options.registration.empty()) {
                std::cout << workspace->adoptRegistration(options.registration, options.spawn) << '\n';
                return 0;
            }
            options.cache = workspace->cache();
            if (!options.spawn && !workspace->revision().empty()) {
                std::ifstream info(options.cache.parent_path() / "spawn.txt");
                eld::world::TilePosition tile;
                if (!(info >> tile.x >> tile.y >> tile.plane)) {
                    throw std::runtime_error("Invalid playtest spawn in editor revision");
                }
                options.spawn = tile;
            }
        }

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

        eld::client::Client client(server, !options.offline, options.title, std::move(project), {},
                                   options.cache, std::move(workspace), options.spawn, options.logRegions);
        return client.run(authoring ? &*authoring : nullptr);
    } catch (const std::exception& error) {
        std::cerr << "ElClient fatal | " << error.what() << '\n';
        return 1;
    }
}
