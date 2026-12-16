#include "app/ElServerApp.h"

#include "../../OakwatchWoodcutting.h"
#include "../../StarterMining.h"
#include "../../StarterFiremaking.h"
#include "InteractionPackets.h"

#include <algorithm>
#include <csignal>
#include <iostream>
#include <utility>

#include "app/MultiplayerDemo.h"
#include "app/LiveGameplayTiming.h"
#include "app/OakwatchMeleeContent.h"
#include "app/ServerRunLoop.h"
#include "assets/Assets.h"
#include "game/GameWorld.h"
#include "world/region/RegionLoader.h"
#include "TcpServer.h"

namespace eld::elserver
{
    namespace
    {
        game::GameplayContent oakwatchContent(const world::World& world, game::ItemId logs)
        {
            using namespace eld::app::oakwatch;
            const auto* region = world.region(RegionId);
            if (!region) {
                throw std::runtime_error("Oakwatch gameplay region 12850 is unavailable");
            }
            treePlacement(*region);

            const auto bronze = static_cast<game::ItemId>(BronzeAxe);
            const auto iron = static_cast<game::ItemId>(IronAxe);
            const auto steel = static_cast<game::ItemId>(SteelAxe);
            const auto tree = static_cast<game::TreeId>(Tree);
            game::GameplayContent content;
            content.items = {{bronze, 1}, {iron, 1}, {steel, 1}, {logs, 1}};
            content.axes = {{bronze, 1, 1}, {iron, 1, 2}, {steel, 6, 3}};
            content.trees = {{tree, {logs, 1}, 250, 1, 2, 8, 8,
                              {{bronze, 64, 200}, {iron, 96, 300}, {steel, 128, 400}}}};
            content.treeSpawns = {{std::string(TreePlacementKey), tree, TreeAnchor, TreeWidth, TreeLength}};
            content.startingItems = {{bronze, 1}};
            content.groundItems.privateTicks = 6;
            return content;
        }
    }

    int ElServerApp::run(std::uint16_t port, bool demo, bool melee, bool skilling, bool combined)
    {
        try {
            constexpr std::size_t MilestonePlayerLimit = 8;
            const auto center = skilling ? app::starter::CopperApproach : world::TilePosition{3232, 3232, 0};
            eld::asset::Assets assets;
            const eld::world::RegionLoader regionLoader(assets.regions, assets.locations);
            eld::world::World regions;
            auto regionIds = eld::world::World::desiredRegionIds(
                eld::world::World::regionCoordAt(center));
            if (combined) {
                const auto miningRegions = eld::world::World::desiredRegionIds(
                    eld::world::World::regionCoordAt(app::starter::CopperApproach));
                for (const auto id : miningRegions) {
                    if (std::ranges::find(regionIds, id) == regionIds.end()) {
                        regionIds.push_back(id);
                    }
                }
            }
            for (const auto id : regionIds) {
                try {
                    regions.insertRegion(regionLoader.load(*assets.regions.read(id)));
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
            game::GameplayContent content;
            if (!skilling) {
                const auto logs = combined ? app::starter::OrdinaryLogs :
                    static_cast<game::ItemId>(app::oakwatch::Logs);
                content = oakwatchContent(regions, logs);
            }
            if (skilling || combined) {
                app::starter::addMining(content);
                app::starter::addFiremaking(content);
                if (skilling) {
                    spawns = content.firemaking->allowedTiles;
                }
                auto& firemaking = *content.firemaking;
                firemaking.allowedTiles.clear();
                app::starter::addFiremakingArea(firemaking, regions, app::starter::CopperAnchor);
                if (combined) {
                    app::starter::addFiremakingArea(firemaking, regions, center);
                }
                content.startingItems.push_back({app::starter::OrdinaryLogs, 2});
            }
            if (melee || combined) {
                addOakwatchMeleeContent(content);
            }
            useRunningTick(content);
            game::GameWorld world(std::move(regions), std::move(spawns), MilestonePlayerLimit, std::move(content));
            asio::io_context io;
            ServerRunLoop loop(io, world, app::PlayerRunStep,
                               combined ? protocol::CombinedReviewContentId :
                               skilling ? protocol::SkillingDraftContentId :
                               melee ? app::oakwatch::melee::CompatibilityId : app::oakwatch::CompatibilityId);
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
