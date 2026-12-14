#pragma once

#include "GameplayFixture.h"

namespace eld::game::test
{
    inline constexpr auto Sword = ItemId{5};
    inline constexpr auto Bones = ItemId{6};
    inline constexpr auto FixtureBlade = ItemId{7};

    inline GameplayContent meleeContent()
    {
        GameplayContent content;
        content.items = {{Sword, 1}, {Bones, 1}, {FixtureBlade, 1}};
        content.equipment = {{Sword, 1, 4, 5, 1, 4}, {FixtureBlade, 1, 4, 5, 1, 2}};
        content.startingItems = {{Sword, 1}};
        return content;
    }
}
