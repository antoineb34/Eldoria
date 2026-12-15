#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "Packet.h"
#include "Tile.h"

namespace eld::protocol
{
    inline constexpr std::size_t MaxWalkSteps = 512;

    struct WalkStep
    {
        std::int8_t dx = 0;
        std::int8_t dy = 0;

        bool operator==(const WalkStep&) const = default;
    };

    struct WalkRequest
    {
        std::uint32_t sequence = 0;
        Tile source;
        std::vector<WalkStep> steps;
    };

    std::vector<std::uint8_t> encode(const WalkRequest& packet);
    WalkRequest decodeWalkRequest(const Packet& packet);
}
