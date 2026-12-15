#pragma once

#include <cstdint>
#include <vector>

#include "Packet.h"
#include "Tile.h"

namespace eld::protocol
{
    enum class Facing : std::uint8_t
    {
        North, NorthEast, East, SouthEast, South, SouthWest, West, NorthWest
    };

    enum class WalkOutcome : std::uint8_t
    {
        None, Accepted, Rejected, Interrupted
    };

    struct WorldJoined
    {
        std::uint32_t selfId = 0;
        std::uint16_t tickMilliseconds = 0;
    };

    struct PlayerState
    {
        std::uint32_t playerId = 0;
        Tile tile;
        Facing facing = Facing::South;

        bool operator==(const PlayerState&) const = default;
    };

    struct WorldSnapshot
    {
        std::uint32_t tick = 0;
        std::uint32_t lastWalkSequence = 0;
        WalkOutcome walkOutcome = WalkOutcome::None;
        std::uint16_t stepsTaken = 0;
        std::vector<PlayerState> players;
    };

    std::vector<std::uint8_t> encode(const WorldJoined& packet);
    std::vector<std::uint8_t> encode(const WorldSnapshot& packet);
    WorldJoined decodeWorldJoined(const Packet& packet);
    WorldSnapshot decodeWorldSnapshot(const Packet& packet);
}
