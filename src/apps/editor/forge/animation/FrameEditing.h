#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "animation/FrameSet.h"

namespace eld::forge::animation {

void insertSlot(assets::animation::FrameSet& draft, std::size_t slot, assets::animation::SkeletonSlot value);
void removeSlot(assets::animation::FrameSet& draft, std::size_t slot);
void setTransformType(assets::animation::FrameSet& draft, std::size_t slot, assets::animation::TransformType type);
void assignGroups(assets::animation::FrameSet& draft, std::size_t slot, std::span<const std::uint8_t> groups);
std::uint16_t createFrame(assets::animation::FrameSet& draft, std::uint16_t id, std::uint8_t delay);
std::uint16_t duplicateFrame(assets::animation::FrameSet& draft, std::uint16_t source, std::uint16_t id);
void deleteFrame(assets::animation::FrameSet& draft, std::uint16_t id);
void setDelay(assets::animation::FrameSet& draft, std::uint16_t id, std::uint8_t delay);
void copyTransforms(assets::animation::FrameSet& draft, std::uint16_t source, std::uint16_t target);
void setTransform(assets::animation::FrameSet& draft, std::uint16_t id, assets::animation::FrameTransform transform);
void removeTransform(assets::animation::FrameSet& draft, std::uint16_t id, std::uint16_t slot);

}
