#pragma once

#include "../../OakwatchMelee.h"
#include "game/GameplayContent.h"

namespace eld::elserver
{
    // Adds the melee profile to the existing Oakwatch item and tree catalog.
    inline void addOakwatchMeleeContent(game::GameplayContent& content)
    {
        using namespace app::oakwatch::melee;
        constexpr auto sword = static_cast<game::ItemId>(BronzeSword);
        constexpr auto bones = static_cast<game::ItemId>(Bones);
        constexpr auto goblin = static_cast<game::NpcDefinitionId>(Goblin);
        content.items.push_back({sword, 1});
        content.items.push_back({bones, 1});
        content.equipment.push_back({sword, 1, 4, 5, 1, 4});
        content.startingItems.push_back({sword, 1});
        content.npcDefinitions.push_back({
            .id = goblin, .maxHealth = 5, .attackRoll = 640, .maxHit = 1, .attackTicks = 4,
            .leashRadius = 3, .wanderRadius = 1, .wanderTicks = 5, .deathTicks = 2, .respawnTicks = 35,
            .loot = game::ItemStack{bones, 1},
        });
        content.npcSpawns.push_back({goblin, GoblinHome});
        content.playerDeath.respawn = SafeRespawn;
    }
}
