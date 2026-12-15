#pragma once

#include <cstdint>
#include <vector>

#include "spot_animation/SpotAnimationData.h"

namespace eld::spot_animation {

class SpotAnimationEncoder {
public:
    std::vector<std::uint8_t> encode(const SpotAnimationData& data) const;
};

}
