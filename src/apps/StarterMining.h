#pragma once

#include "game/GameplayContent.h"

namespace eld::app::starter
{
    inline constexpr auto BronzePickaxe = game::ItemId{1265};
    inline constexpr auto CopperOre = game::ItemId{436};
    inline constexpr auto CopperRock = game::RockId{1};
    inline constexpr std::uint16_t CopperReadyLocation = 2090;
    inline constexpr std::uint16_t CopperDepletedLocation = 450;
    inline constexpr std::uint16_t BronzeMiningSequence = 625;

    // Southeast Varrock mine, native region 13108, local (22, 33).
    inline constexpr world::TilePosition CopperAnchor{3286, 3361, 0};
    inline constexpr world::TilePosition CopperApproach{3286, 3362, 0};

    inline void addMining(game::GameplayContent& content)
    {
        content.items.push_back({BronzePickaxe, 1});
        content.items.push_back({CopperOre, 1});
        content.startingItems.push_back({BronzePickaxe, 1});
        content.pickaxe = game::PickaxeDefinition{BronzePickaxe, 1, 8};
        content.rocks.push_back({CopperRock, {CopperOre, 1}, 175, 1, 4, 100, 350});
        content.rockSpawns.push_back({"varrock-southeast-copper", CopperRock, CopperAnchor, 1, 1});
    }
}
