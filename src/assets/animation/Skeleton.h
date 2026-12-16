#pragma once

#include <cstdint>
#include <vector>

namespace eld::assets::animation {

enum class TransformType : std::uint8_t {
    Pivot = 0,
    Translate = 1,
    Rotate = 2,
    Scale = 3,
    Unknown4 = 4,
    Alpha = 5
};

struct SkeletonSlot {
    TransformType type = TransformType::Pivot;
    std::vector<std::uint8_t> groups;
    bool operator==(const SkeletonSlot&) const = default;
};

struct Skeleton {
    std::vector<SkeletonSlot> slots;
    bool operator==(const Skeleton&) const = default;
};

}
