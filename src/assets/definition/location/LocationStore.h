#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/location/LocationDecoder.h"
#include "definition/location/LocationEncoder.h"

namespace eld::location {

class LocationStore : public definition::IndexedDefinitionStore<LocationDefinition, LocationDecoder, LocationEncoder> {
public:
    explicit LocationStore(const cache::Cache& cache, std::shared_ptr<const archive::Archive> snapshot = {})
        : IndexedDefinitionStore(cache, std::move(snapshot), "loc.dat", "loc.idx", "location") {}
};

}
