#pragma once

#include <cstdint>

namespace eld::protocol
{
    inline constexpr std::uint16_t ProtocolVersion = 4;

    // The movement-only branch fixture has no gameplay catalog.
    // The authored world selects its own compatibility ID during integration.
    inline constexpr std::uint32_t MovementDemoCompatibilityId = 1;
}
