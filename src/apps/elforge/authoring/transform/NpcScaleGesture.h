#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace eld::elforge {

// Native NPC scale is 128-based. Both horizontal axes share one field.
struct NpcScaleValues {
    std::uint16_t horizontal = 128;
    std::uint16_t vertical = 128;
    bool operator==(const NpcScaleValues&) const = default;
};

inline NpcScaleValues scaleNpcAppearance(NpcScaleValues base,
                                         bool vertical, float factor) {
    if (!std::isfinite(factor) || factor <= 0.f || factor == 1.f)
        return base;
    auto& value = vertical ? base.vertical : base.horizontal;
    value = static_cast<std::uint16_t>(std::lround(std::clamp(
        std::max(1.f, static_cast<float>(value)) * factor, 1.f, 65535.f)));
    return base;
}

}
