#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "world/Position.h"

namespace eld::elserver
{
    using PlayerId = std::uint32_t;

    enum class WalkOutcome
    {
        None, Accepted, Rejected, Interrupted
    };

    struct WalkCommand
    {
        std::uint32_t sequence = 0;
        eld::world::TilePosition source;
        std::vector<eld::world::TilePosition> route;
    };

    struct Player
    {
        eld::world::TilePosition position;
        eld::world::FacingDirection facing = eld::world::FacingDirection::South;
        std::vector<eld::world::TilePosition> route;
        std::uint32_t lastWalkSequence = 0;
        WalkOutcome outcome = WalkOutcome::None;
        std::size_t stepsTaken = 0;
    };
}
