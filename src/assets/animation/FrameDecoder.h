#pragma once

#include <cstdint>
#include <span>

#include "animation/FrameSet.h"

namespace eld::assets::animation {

class FrameDecoder {
public:
    FrameSet decode(
        std::span<const std::uint8_t> payload
    ) const;
};

}
