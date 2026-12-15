#pragma once

#include <cstdint>
#include <vector>

#include "animation/AnimationData.h"

namespace eld::animation {

class AnimationEncoder {
public:
    // Encodes one uncompressed Index 2 file, including its frames and skeleton.
    std::vector<std::uint8_t> encode(const AnimationData& data) const;
};

}
