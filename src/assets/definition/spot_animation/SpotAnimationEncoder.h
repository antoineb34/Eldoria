#pragma once

#include <cstdint>
#include <vector>

#include "definition/spot_animation/SpotAnimationDefinition.h"

namespace eld::spot_animation {

class SpotAnimationEncoder {
public:
    std::vector<std::uint8_t> encode(const SpotAnimationDefinition& data) const;
};

}
