#pragma once

#include "GameplayFixture.h"

namespace eld::game::test
{
    inline constexpr auto Sword = ItemId{5};
    inline constexpr auto Bones = ItemId{6};
    inline constexpr auto FixtureBlade = ItemId{7};
    inline constexpr auto Goblin = NpcDefinitionId{1};

    inline GameplayContent meleeContent()
    {
        GameplayContent content;
        content.items = {{Sword, 1}, {Bones, 1}, {FixtureBlade, 1}};
        content.equipment = {{Sword, 1, 4, 5, 1, 4}, {FixtureBlade, 1, 4, 5, 1, 2}};
        content.startingItems = {{Sword, 1}};
        return content;
    }

    inline GameplayContent goblinContent()
    {
        auto content = meleeContent();
        content.npcDefinitions.push_back({.id = Goblin, .maxHealth = 5, .attackRoll = 640, .maxHit = 1});
        content.npcSpawns.push_back({Goblin, {10, 10, 0}});
        content.playerDeath.respawn = world::TilePosition{4, 4, 0};
        return content;
    }
}
