#pragma once

#include <cstdint>

#include "world/Position.h"

namespace eld::game
{
    enum class FireId : std::uint32_t {};

    struct ActiveFire
    {
        FireId id{};
        world::TilePosition tile;
        std::uint32_t startTick = 0;
        std::uint64_t expiryTick = 0;
    };
}
