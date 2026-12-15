#pragma once

#include <cstdint>
#include <span>

#include "animation/FrameData.h"

namespace eld::animation {

class FrameDecoder {
public:
    FrameSetData decode(
        std::span<const std::uint8_t> payload
    ) const;
};

}
