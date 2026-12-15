#pragma once

#include <memory>

#include "model/ModelData.h"
#include "animation/AnimationData.h"
#include "spot_animation/SpotAnimationData.h"

namespace eld::spot_animation {

struct SpotAnimationResource {
    SpotAnimationData data;

    const eld::model::ModelData*
        model = nullptr;

    std::shared_ptr<const eld::animation::AnimationData> sequence;
};

}
