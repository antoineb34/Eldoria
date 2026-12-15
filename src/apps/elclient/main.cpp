#include "Client.h"
#include "AuthoringStdio.h"
#include "../OakwatchMelee.h"
#include "../OakwatchWoodcutting.h"

#include <charconv>
#include <iostream>
#include <fstream>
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
    bool combined = false;
    std::string title = "Eldoria";
    std::filesystem::path cache = "cache";
    std::filesystem::path editorWorkspace;
    std::filesystem::path authoringCaptures;
    std::string requestedRevision;
    std::filesystem::path staticRegistration;
    std::optional<eld::world::TilePosition> spawn;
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
        } else if (arg == "--combined-review") {
            combined = true;
        } else if (arg == "--skilling-draft") {
            skilling = true;
        } else if (arg == "--melee") {
            melee = true;
        } else if (arg == "--title" && index + 1 < argc) {
            title = argv[++index];
        } else if (arg == "--cache" && index + 1 < argc) {
            cache = argv[++index];
        } else if (arg == "--editor-workspace" && index + 1 < argc) {
            editorWorkspace = argv[++index];
        } else if (arg == "--authoring-stdio" && index + 1 < argc) {
            authoringCaptures = argv[++index];
        } else if (arg == "--adopt-static-scenery" && index + 1 < argc) {
            staticRegistration = argv[++index];
        } else if (arg == "--revision" && index + 1 < argc) {
            requestedRevision = argv[++index];
        } else if (arg == "--spawn" && index + 2 < argc) {
            eld::world::TilePosition location;
            const auto parse = [](std::string_view value, int& number) {
                const auto end = value.data() + value.size();
                const auto result = std::from_chars(value.data(), end, number);
                return result.ec == std::errc{} && result.ptr == end && number >= 0 && number < 16384;
            };
            if (!parse(argv[++index], location.x) || !parse(argv[++index], location.y)) {
                std::cerr << "ElClient: invalid spawn tile\n";
                return 1;
            }
            spawn = location;
        } else {
            std::cerr << "Usage: elclient [--offline | --port PORT] [--title TITLE] [--cache DIR] [--melee | --skilling-draft | --combined-review]\n"
                         "  Offline options: [--spawn X Y] [--editor-workspace DIR [--revision NAME] [--authoring-stdio CAPTURE_DIR]]\n"
                         "  Static registration: --adopt-static-scenery STAGE (offline workspace)\n";
            return 1;
        }
    }

    if ((!editorWorkspace.empty() && (!offline || !allowOffline)) ||
        ((!requestedRevision.empty() || !staticRegistration.empty()) && editorWorkspace.empty()) || (spawn && !offline)) {
        std::cerr << "ElClient: the editor workspace and custom spawn require explicit --offline mode\n";
        return 1;
    }
    if ((skilling && (offline || melee)) || (combined && (offline || melee || skilling))) {
        std::cerr << "ElClient: Select only one online content profile\n";
        return 1;
    }
    if (!authoringCaptures.empty() && (!offline || editorWorkspace.empty() || !staticRegistration.empty())) {
        std::cerr << "ElClient: --authoring-stdio requires an offline editor workspace without registration\n";
        return 1;
    }
    eld::client::ClientSession server(combined ? eld::protocol::CombinedReviewContentId :
        skilling ? eld::protocol::SkillingDraftContentId :
        melee ? eld::app::oakwatch::melee::CompatibilityId : eld::app::oakwatch::CompatibilityId);
    if (!offline) {
        try {
            server.connect("127.0.0.1", port);
        } catch (const std::exception& error) {
            std::cerr << "network | connection failed | " << error.what() << '\n';
            if (!allowOffline || skilling || combined) {
                return 1;
            }
            server.stop();
            offline = true;
        }
    }

    try {
        // Existing client diagnostics use cout. Reserve the original stream for
        // the line protocol only in the explicitly requested authoring process.
        std::ostream authoringOutput(std::cout.rdbuf());
        std::optional<eld::client::AuthoringStdio> authoring;
        if (!authoringCaptures.empty()) {
            authoring.emplace(authoringOutput, editorWorkspace, authoringCaptures);
            std::cout.rdbuf(std::cerr.rdbuf());
        }
        std::optional<eld::runtime::map::PlacementRevisions> workspace;
        if (!editorWorkspace.empty()) {
            workspace.emplace(editorWorkspace, cache, requestedRevision);
            if (!staticRegistration.empty()) {
                std::cout << workspace->adoptRegistration(staticRegistration, spawn) << '\n';
                return 0;
            }
            cache = workspace->cache();
            if (!spawn && !workspace->revision().empty()) {
                std::ifstream info(cache.parent_path() / "spawn.txt");
                eld::world::TilePosition tile;
                if (!(info >> tile.x >> tile.y >> tile.plane)) {
                    throw std::runtime_error("Invalid playtest spawn in editor revision");
                }
                spawn = tile;
            }
        }
        eld::client::Client client(server, !offline, title, {}, cache, std::move(workspace), spawn);
        return client.run(authoring ? &*authoring : nullptr);
    } catch (const std::exception& error) {
        std::cerr << "ElClient fatal | " << error.what() << '\n';
        return 1;
    }
}
