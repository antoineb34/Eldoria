#pragma once

#include <optional>

#include "assets/model/Model.h"
#include "sequence/SequenceResource.h"
#include "spot_animation/SpotAnimationDefinition.h"

namespace eld::spot_animation {

struct SpotAnimationResource {
    SpotAnimationDefinition data;

    std::optional<eld::assets::model::Model> model;

    const eld::sequence::SequenceResource*
        sequence = nullptr;
};

}
