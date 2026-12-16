#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/floor/FloorDecoder.h"
#include "definition/floor/FloorEncoder.h"

namespace eld::floor {

class FloorStore : public definition::IndexedDefinitionStore<FloorDefinition, FloorDecoder, FloorEncoder> {
    static constexpr auto DataMember = "flo.dat";
    static constexpr auto IndexMember = "flo.idx";
public:
    static auto nativeTableBytes(const archive::Archive& source) {
        return IndexedDefinitionStore::nativeTableBytes(source, DataMember, IndexMember);
    }

    explicit FloorStore(const cache::Cache& cache, std::shared_ptr<const archive::Archive> snapshot = {})
        : IndexedDefinitionStore(cache, std::move(snapshot), DataMember, IndexMember, "floor") { count(); }
};

}
