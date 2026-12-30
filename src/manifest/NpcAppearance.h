#pragma once

#include <cstdint>
#include <optional>

namespace eld::manifest {

struct NpcAppearance {
    std::uint32_t npc;
    std::uint16_t nativeNpc;
    std::optional<std::uint16_t> attack;
    std::optional<std::uint16_t> block;
    std::optional<std::uint16_t> death;
};

}
