#include "app/ElServerApp.h"

#include "InteractionPackets.h"
#include "app/GameplayContentLoader.h"
#include "protocol/GameplayTiming.h"

#include <csignal>
#include <iostream>
#include <set>
#include <utility>

#include "app/MultiplayerDemo.h"
#include "app/ServerRunLoop.h"
#include "assets/Assets.h"
#include "game/GameWorld.h"
#include "world/region/RegionLoader.h"
#include "TcpServer.h"

namespace eld::elserver
{
    int ElServerApp::run(const ServerOptions& options)
    {
        try {
            const auto project = app::content::load(options.project, options.world, options.profile);
            if (project.skilling.has_value() != protocol::hasSkillingContent(project.compatibilityId)) {
                throw std::invalid_argument("Content skilling features do not match its wire compatibility ID");
            }
            asset::Assets assets(options.cache);
            project.validateAssets(assets);
            const world::RegionLoader loader(assets.regions, assets.locations);
            world::World regions;
            std::set<std::uint16_t> loaded;
            const auto load = [&](std::uint16_t id) {
                if (!loaded.insert(id).second) return;
                regions.insertRegion(loader.load(*assets.regions.read(id)));
            };
            for (const auto id : project.regions) load(id);
            for (const auto center : project.regionCenters) {
                for (const auto id : world::World::desiredRegionIds(world::World::regionCoordAt(center))) {
                    try {
                        load(id);
                    } catch (const std::exception& error) {
                        if (options.logRegions) {
                            std::cerr << "world | could not load optional region " << id << " | " << error.what() << '\n';
                        }
                    }
                }
            }
            if (!regions.regionAt(project.initialTile)) throw std::invalid_argument("World start region is unavailable");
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
