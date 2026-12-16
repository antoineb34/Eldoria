#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/spot_animation/SpotAnimationDecoder.h"
#include "definition/spot_animation/SpotAnimationEncoder.h"

namespace eld::spot_animation {

class SpotAnimationStore : public definition::IndexedDefinitionStore<SpotAnimationDefinition, SpotAnimationDecoder, SpotAnimationEncoder> {
public:
    explicit SpotAnimationStore(const cache::Cache& cache)
        : SpotAnimationStore(std::make_shared<definition::DefinitionArchive>(cache)) {}

    explicit SpotAnimationStore(std::shared_ptr<definition::DefinitionArchive> archive)
        : IndexedDefinitionStore(std::move(archive), "spotanim.dat", "spotanim.idx", "spot-animation") {}
};

}
