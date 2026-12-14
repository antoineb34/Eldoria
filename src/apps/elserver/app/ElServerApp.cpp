#include "app/ElServerApp.h"

#include <csignal>
#include <iostream>
#include <utility>

#include "app/MultiplayerDemo.h"
#include "app/ServerRunLoop.h"
#include "assets/AssetManager.h"
#include "game/GameWorld.h"
#include "map/RegionProvider.h"
#include "TcpServer.h"

namespace eld::elserver
{
    int ElServerApp::run(std::uint16_t port, bool demo)
    {
        try {
            constexpr std::size_t MilestonePlayerLimit = 8;
            const eld::world::TilePosition center{3232, 3232, 0};
            eld::asset::AssetManager assets;
            const eld::runtime::map::RegionProvider provider(assets.maps, assets.locations);
            eld::world::World regions;
            const auto regionIds = eld::world::World::desiredRegionIds(
                eld::world::World::regionCoordAt(center));
            for (const auto id : regionIds) {
                try {
                    regions.insertRegion(provider.load(id));
                } catch (const std::exception& error) {
                    std::cerr << "world | could not load region " << id << " | " << error.what() << '\n';
                }
            }

            std::vector<eld::world::TilePosition> spawns{center};
            for (int y = -2; y <= 2; ++y) {
                for (int x = -2; x <= 2; ++x) {
                    if (x != 0 || y != 0) {
                        spawns.push_back({center.x + x, center.y + y, center.plane});
                    }
                }
            }
            if (demo) {
                prepareMultiplayerDemo(regions, spawns);
            }
            game::GameWorld world(std::move(regions), std::move(spawns), MilestonePlayerLimit);
            asio::io_context io;
            ServerRunLoop loop(io, world);
            eld::network::TcpServer server(io, {asio::ip::address_v4::loopback(), port},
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
