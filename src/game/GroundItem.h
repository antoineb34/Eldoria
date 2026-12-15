#pragma once

#include "Command.h"
#include "Inventory.h"

namespace eld::game
{
    struct GroundItemView
    {
        GroundItemId id{};
        ItemStack stack;
        world::TilePosition tile;
    };

    struct GroundItem
    {
        GroundItemView view;
        PlayerId owner = 0;
        std::uint64_t publicTick = 0;
        std::uint64_t expiryTick = 0;

        bool visibleTo(PlayerId viewer, std::uint32_t tick) const noexcept
        {
            return tick < expiryTick && (viewer == owner || tick >= publicTick);
        }
    };
}
