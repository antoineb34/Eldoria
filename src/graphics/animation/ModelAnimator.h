#pragma once

#include <cstddef>
#include <span>

#include "animation/FrameSet.h"
#include "assets/model/Model.h"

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
    eld::assets::model::Model mesh;
    AnimationApplyStats stats;
};

class ModelAnimator {
public:
    AnimatedModelFrame apply(
        const eld::assets::model::Model& source,
        const eld::assets::animation::Frame& frame,
        std::span<const eld::assets::animation::SkeletonSlot> skeleton
    ) const;

    AnimationApplyStats applyInPlace(
        eld::assets::model::Model& mesh,
        const eld::assets::animation::Frame& frame,
        std::span<const eld::assets::animation::SkeletonSlot> skeleton
    ) const;
};

}
