#pragma once

#include "world/Position.h"

namespace eld::client {

using eld::world::FacingDirection;

inline constexpr std::uint16_t PlayerIdleSequence = 808;
inline constexpr std::uint16_t PlayerWalkSequence = 819;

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
