#pragma once

#include "model/ModelStore.h"
#include "sequence/SequenceLoader.h"
#include "spot_animation/SpotAnimationData.h"
#include "spot_animation/SpotAnimationResource.h"

namespace eld::spot_animation {

class SpotAnimationAssembler {
public:
    SpotAnimationAssembler() = default;

    SpotAnimationAssembler(
        const eld::model::ModelStore& models,
        const eld::sequence::SequenceLoader& sequences
    );

    SpotAnimationResource assemble(
        SpotAnimationData data
    ) const;

private:
    const eld::model::ModelStore* models_ = nullptr;
    const eld::sequence::SequenceLoader* sequences_ = nullptr;
};

}
