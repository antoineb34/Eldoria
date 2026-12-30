#pragma once

#include <optional>
#include <vector>

#include "Actor.h"
#include "rules/NpcRules.h"
#include "world/Position.h"

namespace eld::game
{
    struct Npc
    {
        NpcRef ref;
        NpcDefinitionId definition{};
        world::TilePosition position;
        world::FacingDirection facing = world::FacingDirection::South;
        Health health;
        LifePhase phase = LifePhase::Alive;

        world::TilePosition home;
        world::FacingDirection homeFacing = world::FacingDirection::South;
        std::uint64_t phaseUntilTick = 0;
        std::uint64_t nextWanderTick = 0;
        std::optional<PlayerRef> retaliatingTo;
        std::uint64_t nextAttackTick = 0;
        bool returningHome = false;
        struct Contribution
        {
            PlayerId player = 0;
            std::uint32_t damage = 0;
        };
        struct LootAward
        {
            PlayerId owner = 0;
            ItemStack stack;
        };
        // The first applied hit fixes an entry's position for loot ties.
        std::vector<Contribution> contributions;
        std::optional<LootAward> pendingLoot;
    };
}
