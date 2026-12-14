#pragma once

#include <algorithm>
#include <cstddef>
#include <vector>

#include "game/GameWorld.h"

namespace eld::game::test
{
    inline constexpr auto Bronze = ItemId{1};
    inline constexpr auto Iron = ItemId{2};
    inline constexpr auto Steel = ItemId{3};
    inline constexpr auto Logs = ItemId{4};
    inline constexpr auto Coins = ItemId{5};
    inline constexpr auto RegularTree = TreeId{1};

    inline GameplayContent basicContent()
    {
        GameplayContent content;
        content.items = {{Bronze, 1}, {Iron, 1}, {Steel, 1}, {Logs, 1}, {Coins, 1000}};
        content.axes = {{Bronze, 1, 1}, {Iron, 1, 2}, {Steel, 6, 3}};
        content.trees = {{RegularTree, {Logs, 1}, 250, 1, 2, 3, 3,
                          {{Bronze, 64, 200}, {Iron, 96, 300}, {Steel, 128, 400}}}};
        content.treeSpawns = {{"east-tree", RegularTree, {8, 8, 0}, 1, 2}};
        content.startingItems = {{Bronze, 1}};
        return content;
    }

    inline world::Region region(int originX)
    {
        constexpr int size = world::World::RegionSize;
        constexpr int planes = 2;
        return {
            static_cast<std::uint16_t>((originX / size) << 8),
            world::Terrain({originX, 0}, size, size, planes,
                std::vector<float>(planes * (size + 1) * (size + 1)),
                std::vector<world::Tile>(planes * size * size)),
            {}
        };
    }

    inline world::World spatialWorld(const GameplayContent& content)
    {
        world::World world;
        world.insertRegion(region(0));
        world.insertRegion(region(world::World::RegionSize));
        for (const auto& spawn : content.treeSpawns) {
            for (int dx = 0; dx < spawn.width; ++dx) {
                for (int dy = 0; dy < spawn.length; ++dy) {
                    const world::TilePosition tile{spawn.anchor.x + dx, spawn.anchor.y + dy, spawn.anchor.plane};
                    world.regionAt(tile)->collision.blockTile(tile);
                }
            }
        }
        return world;
    }

    inline std::uint32_t quantity(const Inventory& inventory, ItemId item)
    {
        std::uint32_t total = 0;
        for (const auto& slot : inventory.slots()) {
            if (slot && slot->item == item) {
                total += slot->quantity;
            }
        }
        return total;
    }

    inline bool reported(const std::vector<CommandOutcome>& outcomes, PlayerId player,
                         CommandSequence sequence, OutcomePhase phase, OutcomeCode code)
    {
        return std::ranges::find(outcomes, CommandOutcome{player, sequence, phase, code}) != outcomes.end();
    }
}
