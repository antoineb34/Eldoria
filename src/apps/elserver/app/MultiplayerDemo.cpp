#include "app/MultiplayerDemo.h"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace eld::elserver
{
    void prepareMultiplayerDemo(eld::world::World& world,
                                std::vector<eld::world::TilePosition>& spawns)
    {
        const auto candidate = std::ranges::find_if(spawns, [&world](const auto& tile) {
            const eld::world::TilePosition east{tile.x + 1, tile.y, tile.plane};
            const eld::world::TilePosition west{tile.x - 1, tile.y, tile.plane};
            const eld::world::TilePosition furtherWest{tile.x - 2, tile.y, tile.plane};
            const eld::world::TilePosition north{tile.x, tile.y + 1, tile.plane};
            return world.canMove(tile, east) && world.canMove(tile, west) &&
                world.canMove(west, furtherWest) && world.canMove(tile, north);
        });
        if (candidate == spawns.end()) {
            throw std::runtime_error("Multiplayer demo requires a walkable launch area");
        }

        const auto anchor = *candidate;
        const eld::world::TilePosition otherSpawn{anchor.x - 2, anchor.y, anchor.plane};
        world.regionAt(anchor)->collision.blockEdge(anchor, 1, 0);

        std::erase(spawns, anchor);
        std::erase(spawns, otherSpawn);
        spawns.insert(spawns.begin(), {anchor, otherSpawn});

        std::cout << "demo | Player A spawn=" << anchor.x << ',' << anchor.y
                  << " | Player B spawn=" << otherSpawn.x << ',' << otherSpawn.y
                  << " | L at Player A spawn demonstrates correction" << std::endl;
    }
}
