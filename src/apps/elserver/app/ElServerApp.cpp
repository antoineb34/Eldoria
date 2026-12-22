#include "app/ElServerApp.h"

#include "app/ServerWorld.h"
#include "app/GameplayContentLoader.h"
#include "protocol/GameplayTiming.h"

#include <csignal>
#include <iostream>
#include <utility>

#include "app/MultiplayerDemo.h"
#include "app/ServerRunLoop.h"
#include "game/GameWorld.h"
#include "TcpServer.h"

namespace eld::elserver
{
    int ElServerApp::run(const ServerOptions& options)
    {
        try {
            const auto project = app::content::load(options.project, options.world, options.profile);
            auto regions = loadServerRegions(options.cache, project, options.logRegions);
            auto spawns = project.playerSpawns;
            for (const auto tile : spawns) {
                const auto* region = regions.regionAt(tile);
                if (!region || (!project.filterBlockedSpawns && region->collision.blocked(tile))) {
                    throw std::invalid_argument("Player spawn is blocked or unloaded at " +
                                                std::to_string(tile.x) + "," + std::to_string(tile.y));
                }
            }
            if (options.demo) prepareMultiplayerDemo(regions, spawns);
            auto content = loadGameplayContent(project, regions);
            game::GameWorld world(std::move(regions), std::move(spawns), project.playerLimit, std::move(content));
            asio::io_context io;
            ServerRunLoop loop(io, world, app::PlayerRunStep, project.compatibilityId);
            network::TcpServer server(io, {asio::ip::address_v4::loopback(), options.port},
                [&loop](auto transport) { loop.addConnection(std::move(transport)); });

            asio::signal_set signals(io, SIGINT, SIGTERM);
            signals.async_wait([&](const std::error_code& error, int) {
                if (!error) {
                    server.stop();
                    loop.stop();
                }
            });
            server.start();
            loop.start();
            io.run();
            return 0;
        } catch (const std::exception& error) {
            std::cerr << "ElServer fatal | " << error.what() << '\n';
            return 1;
        }
    }
}
