#pragma once

#include <cstdint>
#include <vector>

namespace eld::assets::animation {

struct FrameTransform {
    std::uint16_t slot = 0;
    int x = 0;
    int y = 0;
    int z = 0;
    bool operator==(const FrameTransform&) const = default;
};

struct Frame {
    std::uint16_t id = 0;
    std::uint8_t delay = 0;
    std::vector<FrameTransform> transforms;
    bool operator==(const Frame&) const = default;
};

}
