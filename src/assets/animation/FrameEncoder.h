#pragma once

#include <cstdint>
#include <vector>

#include "animation/FrameSet.h"

namespace eld::assets::animation {

class FrameEncoder {
public:
    // Encodes one uncompressed Index 2 file, including its frames and skeleton.
    std::vector<std::uint8_t> encode(const FrameSet& data) const;
};

}
