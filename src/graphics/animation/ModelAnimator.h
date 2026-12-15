#pragma once

#include <cstddef>
#include <span>

#include "animation/AnimationData.h"
#include "model/NativeModel.h"

namespace eld::graphics {

struct AnimationApplyStats {
    std::size_t implicitPivots = 0;
    std::size_t explicitTransforms = 0;
    std::size_t invalidSkeletonSlots = 0;

    std::size_t translatedVertices = 0;
    std::size_t rotatedVertices = 0;
    std::size_t scaledVertices = 0;
    std::size_t alphaFaces = 0;

    std::size_t ignoredUnknownType4 = 0;
};

struct AnimatedModelFrame {
    eld::model::NativeModel mesh;
    AnimationApplyStats stats;
};

class ModelAnimator {
public:
    AnimatedModelFrame apply(
        const eld::model::NativeModel& source,
        const eld::animation::AnimationFrameData& frame,
        std::span<const eld::animation::SkeletonSlot> skeleton
    ) const;

    AnimationApplyStats applyInPlace(
        eld::model::NativeModel& mesh,
        const eld::animation::AnimationFrameData& frame,
        std::span<const eld::animation::SkeletonSlot> skeleton
    ) const;
};

}
