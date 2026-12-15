#pragma once

#include <cstdlib>

#include "world/Position.h"

namespace eld::client {

using eld::world::FacingDirection;

inline constexpr std::uint16_t PlayerIdleSequence = 808;
inline constexpr std::uint16_t PlayerWalkSequence = 819;
inline constexpr std::uint16_t PlayerRunSequence = 824;

inline bool adjacentPlayerStep(const eld::world::TilePosition& from, const eld::world::TilePosition& to)
{
    return from != to && from.plane == to.plane &&
        std::abs(from.x - to.x) <= 1 && std::abs(from.y - to.y) <= 1;
}

struct Player {
    eld::world::TilePosition tile{};

    eld::world::TileLocalPosition local{
        0.5f,
        0.5f
    };

    FacingDirection facing =
        FacingDirection::South;
};

}
