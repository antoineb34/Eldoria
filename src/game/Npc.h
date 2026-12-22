#pragma once

#include <optional>
#include <limits>
#include <vector>

#include "Actor.h"
#include "Inventory.h"
#include "world/Position.h"

namespace eld::game
{
    enum class NpcDefinitionId : std::uint32_t {};

    struct NpcDefinition
    {
        NpcDefinitionId id{};
        std::uint16_t maxHealth = 1;
        std::uint8_t defenceLevel = 1;
        std::int16_t stabDefence = 0;
        std::uint32_t attackRoll = 0;
        std::uint16_t maxHit = 0;
        std::uint16_t attackTicks = 4;
        std::uint16_t retaliationDelayTicks = 1;
        std::uint8_t leashRadius = 4;
        std::uint8_t wanderRadius = 0;
        std::uint16_t wanderTicks = 0;
        std::uint16_t deathTicks = 2;
        std::uint16_t respawnTicks = 35;
        std::optional<ItemStack> loot;
    };

    inline bool validNpcRule(const NpcDefinition& npc) noexcept {
        return npc.id != NpcDefinitionId{} && npc.maxHealth != 0 && npc.defenceLevel != 0 &&
            npc.attackRoll != std::numeric_limits<std::uint32_t>::max() &&
            npc.attackTicks != 0 && npc.retaliationDelayTicks != 0 && npc.leashRadius != 0 &&
            npc.wanderRadius <= npc.leashRadius && (npc.wanderRadius == 0 || npc.wanderTicks != 0) &&
            npc.deathTicks != 0 && npc.respawnTicks != 0;
    }

    struct NpcSpawn
    {
        NpcDefinitionId definition{};
        world::TilePosition home;
        world::FacingDirection facing = world::FacingDirection::South;
    };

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
