#pragma once

#include <cstdint>

#include "world/Position.h"

namespace eld::app::oakwatch::melee
{
    inline constexpr std::uint32_t CompatibilityId = 0x4f414b02;
    inline constexpr std::uint32_t BronzeSword = 5;
    inline constexpr std::uint32_t Bones = 6;
    inline constexpr std::uint32_t Goblin = 1;
    inline constexpr std::uint16_t NativeBronzeSword = 1277;
    inline constexpr std::uint16_t NativeBones = 526;
    inline constexpr std::uint16_t NativeGoblin = 100;
    inline constexpr std::uint16_t SwordStab = 386;
    inline constexpr std::uint16_t GoblinAttack = 309;
    inline constexpr std::uint16_t GoblinBlock = 312;
    inline constexpr std::uint16_t GoblinDeath = 313;
    inline constexpr std::uint16_t PlayerDeath = 836;
    inline constexpr world::TilePosition GoblinHome{3228, 3234, 0};
    inline constexpr world::TilePosition SafeRespawn{3232, 3232, 0};
}
