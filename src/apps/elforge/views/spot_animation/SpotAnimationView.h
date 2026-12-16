#pragma once

#include <optional>

#include "definition/spot_animation/SpotAnimationDefinition.h"
#include "assets/model/Model.h"
#include "model/ModelStore.h"

namespace eld::elforge {

class SpotAnimationView {
public:
    std::optional<eld::assets::model::Model> build(
        const eld::spot_animation::SpotAnimationDefinition& definition,
        const eld::assets::model::ModelStore& repository
    ) const;

    std::optional<eld::assets::model::Model> buildAnimationSource(
        const eld::spot_animation::SpotAnimationDefinition& definition,
        const eld::assets::model::ModelStore& repository
    ) const;

    void prepareAnimatedMesh(
        const eld::spot_animation::SpotAnimationDefinition& definition,
        eld::assets::model::Model& mesh
    ) const;
};

}
