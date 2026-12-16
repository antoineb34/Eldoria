#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "animation/AnimationFrameResource.h"
#include "definition/sequence/SequenceDefinition.h"

namespace eld::sequence {

struct AnimationFrameHandle {
    // Borrows immutable data. The animation pipeline must outlive this handle.
    const eld::animation::AnimationFrameData* frame = nullptr;
    std::span<const eld::animation::SkeletonSlot> skeleton;

    eld::animation::AnimationFrameResource resource() const {
        return {
            *frame,
            skeleton
        };
    }
};


struct ResolvedSequenceFrame {
    AnimationFrameHandle primary;

    std::optional<
        AnimationFrameHandle
    > secondary;
};


struct SequenceResource {
    std::uint16_t id = 0;
    SequenceDefinition data;
    std::vector<ResolvedSequenceFrame> resolvedFrames;
};

}
