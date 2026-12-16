#pragma once

#include <span>

#include "animation/FrameSet.h"

namespace eld::animation {

// The existing SequenceAssembler still returns borrowed frame views. Remove
// these spelling bridges with the definition-only SequenceStore migration.
using AnimationFrameData = eld::assets::animation::Frame;
using SkeletonSlot = eld::assets::animation::SkeletonSlot;

struct AnimationFrameResource {
    const eld::assets::animation::Frame& frame;
    std::span<const eld::assets::animation::SkeletonSlot> skeleton;
};

}
