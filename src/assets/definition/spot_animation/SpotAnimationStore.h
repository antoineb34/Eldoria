#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/spot_animation/SpotAnimationDecoder.h"
#include "definition/spot_animation/SpotAnimationEncoder.h"

namespace eld::spot_animation {

class SpotAnimationStore : public definition::IndexedDefinitionStore<SpotAnimationDefinition, SpotAnimationDecoder, SpotAnimationEncoder> {
public:
    explicit SpotAnimationStore(const cache::Cache& cache, std::shared_ptr<const archive::Archive> snapshot = {})
        : IndexedDefinitionStore(cache, std::move(snapshot), "spotanim.dat", "spotanim.idx", "spot-animation") {}
};

}
