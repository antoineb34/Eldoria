#pragma once

#include "Actor.h"
#include "Inventory.h"
#include "world/Position.h"

namespace eld::game
{
    struct MeleeSwing
    {
        std::uint32_t tick = 0;
        std::uint64_t serial = 0;
        ActorRef attacker;
        ActorRef target;
        ItemId weapon{};
        bool accurate = false;
        std::uint16_t damage = 0;
        std::uint16_t targetHpAfter = 0;
    };

    struct LifeChanged
    {
        std::uint32_t tick = 0;
        ActorRef actor;
        LifePhase phase = LifePhase::Alive;
        world::TilePosition tile;
    };

    using CombatEvent = std::variant<MeleeSwing, LifeChanged>;
}
