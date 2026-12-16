#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/location/LocationDecoder.h"
#include "definition/location/LocationEncoder.h"

namespace eld::location {

class LocationStore : public definition::IndexedDefinitionStore<LocationDefinition, LocationDecoder, LocationEncoder> {
    static constexpr auto DataMember = "loc.dat";
    static constexpr auto IndexMember = "loc.idx";
public:
    static auto nativeTableBytes(const archive::Archive& source) {
        return IndexedDefinitionStore::nativeTableBytes(source, DataMember, IndexMember);
    }

    explicit LocationStore(const cache::Cache& cache, std::shared_ptr<const archive::Archive> snapshot = {})
        : IndexedDefinitionStore(cache, std::move(snapshot), DataMember, IndexMember, "location") {}
};

}
