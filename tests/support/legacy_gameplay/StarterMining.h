#pragma once

#include <array>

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

    inline constexpr auto CopperPlacementKey = "varrock-southeast-copper";

    struct CopperSite
    {
        const char* key;
        world::TilePosition anchor;
        std::uint16_t readyLocation = CopperReadyLocation;
        std::uint16_t depletedLocation = CopperDepletedLocation;
    };

    inline constexpr std::array CopperSites{
        CopperSite{CopperPlacementKey, CopperAnchor},
        CopperSite{"varrock-southeast-copper-3282-3367", {3282, 3367, 0}},
        CopperSite{"varrock-southeast-copper-3282-3368", {3282, 3368, 0}},
        CopperSite{"varrock-southeast-copper-3286-3364", {3286, 3364, 0}},
        CopperSite{"varrock-southeast-copper-3287-3365", {3287, 3365, 0}},
        CopperSite{"varrock-southeast-copper-3288-3361", {3288, 3361, 0}},
        CopperSite{"varrock-southeast-copper-3289-3361", {3289, 3361, 0}},
        CopperSite{"varrock-southeast-copper-3289-3363", {3289, 3363, 0}},
        CopperSite{"varrock-southeast-copper-3290-3362", {3290, 3362, 0}, 2091, 451},
    };

    inline void addMining(game::GameplayContent& content)
    {
        content.items.push_back({BronzePickaxe, 1});
        content.items.push_back({CopperOre, 1});
        content.startingItems.push_back({BronzePickaxe, 1});
        content.pickaxe = game::PickaxeDefinition{BronzePickaxe, 1, 8};
        content.rocks.push_back({CopperRock, {CopperOre, 1}, 175, 1, 4, 100, 350});
        for (const auto& site : CopperSites) {
            content.rockSpawns.push_back({site.key, CopperRock, site.anchor, 1, 1});
        }
    }
}
