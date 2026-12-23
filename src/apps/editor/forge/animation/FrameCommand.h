#pragma once

#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

#include "animation/FrameSet.h"

namespace eld::forge::animation {

struct FrameTarget {
    std::optional<std::uint16_t> fileId;
    bool operator==(const FrameTarget&) const = default;
};

struct InsertSlot {
    std::uint16_t slot;
    assets::animation::SkeletonSlot value;
};

struct RemoveSlot {
    std::uint16_t slot;
};

struct SetTransformType {
    std::uint16_t slot;
    assets::animation::TransformType type;
};

struct AssignGroups {
    std::uint16_t slot;
    std::vector<std::uint8_t> groups;
};

struct CreateFrame {
    std::uint16_t id;
    std::uint8_t delay;
};

struct DuplicateFrame {
    std::uint16_t source;
    std::uint16_t id;
};

struct DeleteFrame {
    std::uint16_t id;
};

struct SetDelay {
    std::uint16_t id;
    std::uint8_t delay;
};

struct CopyTransforms {
    std::uint16_t source;
    std::uint16_t target;
};

struct SetTransform {
    std::uint16_t id;
    assets::animation::FrameTransform transform;
};

struct RemoveTransform {
    std::uint16_t id;
    std::uint16_t slot;
};

using FrameCommand = std::variant<InsertSlot, RemoveSlot, SetTransformType, AssignGroups,
    CreateFrame, DuplicateFrame, DeleteFrame, SetDelay, CopyTransforms, SetTransform, RemoveTransform>;

}
