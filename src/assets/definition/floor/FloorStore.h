#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/floor/FloorDecoder.h"
#include "definition/floor/FloorEncoder.h"

namespace eld::floor {

class FloorStore : public definition::IndexedDefinitionStore<FloorDefinition, FloorDecoder, FloorEncoder> {
public:
    explicit FloorStore(const cache::Cache& cache, std::shared_ptr<const archive::Archive> snapshot = {})
        : IndexedDefinitionStore(cache, std::move(snapshot), "flo.dat", "flo.idx", "floor") { count(); }
};

}
