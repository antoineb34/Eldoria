#pragma once

#include <optional>

#include "model/NativeModel.h"
#include "sequence/SequenceResource.h"
#include "spot_animation/SpotAnimationData.h"

namespace eld::spot_animation {

struct SpotAnimationResource {
    SpotAnimationData data;

    std::optional<eld::model::NativeModel> model;

    const eld::sequence::SequenceResource*
        sequence = nullptr;
};

}
