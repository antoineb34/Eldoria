#pragma once

#include <cstdint>
#include <span>

#include "definition/spot_animation/SpotAnimationDefinition.h"

namespace eld::spot_animation {

class SpotAnimationDecoder {
public:
    SpotAnimationDefinition decode(
        std::span<const std::uint8_t> payload
    ) const;
};

}
