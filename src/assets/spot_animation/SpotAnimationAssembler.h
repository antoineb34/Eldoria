#pragma once

#include "model/ModelStore.h"
#include "sequence/SequenceStore.h"
#include "spot_animation/SpotAnimationData.h"
#include "spot_animation/SpotAnimationResource.h"

namespace eld::spot_animation {

class SpotAnimationAssembler {
public:
    SpotAnimationAssembler() = default;

    SpotAnimationAssembler(
        const eld::assets::model::ModelStore& models,
        const eld::sequence::SequenceStore& sequences
    );

    SpotAnimationResource assemble(
        SpotAnimationData data
    ) const;

private:
    const eld::assets::model::ModelStore* models_ = nullptr;
    const eld::sequence::SequenceStore* sequences_ = nullptr;
};

}
