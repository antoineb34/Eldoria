#pragma once

#include <optional>

#include "spot_animation/SpotAnimationData.h"
#include "model/NativeModel.h"
#include "model/ModelStore.h"

namespace eld::elforge {

class SpotAnimationView {
public:
    std::optional<eld::model::NativeModel> build(
        const eld::spot_animation::SpotAnimationData& definition,
        const eld::model::ModelStore& repository
    ) const;

    std::optional<eld::model::NativeModel> buildAnimationSource(
        const eld::spot_animation::SpotAnimationData& definition,
        const eld::model::ModelStore& repository
    ) const;

    void prepareAnimatedMesh(
        const eld::spot_animation::SpotAnimationData& definition,
        eld::model::NativeModel& mesh
    ) const;
};

}
