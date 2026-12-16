#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/floor/FloorDecoder.h"
#include "definition/floor/FloorEncoder.h"

namespace eld::floor {

class FloorStore : public definition::IndexedDefinitionStore<FloorDefinition, FloorDecoder, FloorEncoder> {
public:
    explicit FloorStore(const cache::Cache& cache)
        : FloorStore(std::make_shared<definition::DefinitionArchive>(cache)) {}

    explicit FloorStore(std::shared_ptr<definition::DefinitionArchive> archive)
        : IndexedDefinitionStore(std::move(archive), "flo.dat", "flo.idx", "floor") { count(); }
};

}
