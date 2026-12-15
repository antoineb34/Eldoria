#pragma once

#include <utility>

#include "game/GameplayContent.h"
#include "world/World.h"

namespace eld::app::starter
{
    inline constexpr auto Tinderbox = game::ItemId{590};
    inline constexpr auto OrdinaryLogs = game::ItemId{1511};
    inline constexpr auto Ashes = game::ItemId{592};
    inline constexpr std::uint16_t FireLocation = 2732;
    inline constexpr std::uint16_t FireLocationSequence = 475;
    inline constexpr std::uint16_t LightLogSequence = 733;

    inline void addFiremakingArea(game::FiremakingSettings& settings, const world::World& world,
                                  const world::TilePosition& center)
    {
        constexpr int Radius = 10;
        for (int y = -Radius; y <= Radius; ++y) {
            for (int x = -Radius; x <= Radius; ++x) {
                const world::TilePosition tile{center.x + x, center.y + y, center.plane};
                const auto* region = world.regionAt(tile);
                if (region && !region->collision.blocked(tile)) {
                    settings.allowedTiles.push_back(tile);
                }
            }
        }
    }

    // Three walkable ground tiles just north of the southeast Varrock Copper rock.
    inline void addFiremaking(game::GameplayContent& content,
                              std::vector<world::TilePosition> allowedTiles = {
                                  {3286, 3363, 0}, {3286, 3362, 0}, {3287, 3364, 0}})
    {
        content.items.push_back({Tinderbox, 1});
        content.items.push_back({Ashes, 1});
        if (!content.findItem(OrdinaryLogs)) {
            content.items.push_back({OrdinaryLogs, 1});
        }
        content.startingItems.push_back({Tinderbox, 1});
        content.firemaking = game::FiremakingSettings{
            Tinderbox, OrdinaryLogs, Ashes, 1, 400, 4, 100, 32, std::move(allowedTiles)
        };
    }
}
