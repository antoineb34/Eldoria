#pragma once

#include <cstdint>
#include <variant>

namespace eld::game
{
    using PlayerId = std::uint32_t;
    enum class NpcId : std::uint32_t {};

    struct NpcRef
    {
        NpcId id{};
        std::uint32_t generation = 0;

        bool operator==(const NpcRef&) const = default;
    };

    struct PlayerRef
    {
        PlayerId id = 0;
        std::uint32_t generation = 0;

        bool operator==(const PlayerRef&) const = default;
    };

    using ActorRef = std::variant<PlayerRef, NpcRef>;

    enum class LifePhase : std::uint8_t { Alive, Dying, WaitingRespawn };

    struct Health
    {
        std::uint16_t current = 1;
        std::uint16_t maximum = 1;
    };
}
