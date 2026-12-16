#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/location/LocationDecoder.h"
#include "definition/location/LocationEncoder.h"

namespace eld::location {

class LocationStore : public definition::IndexedDefinitionStore<LocationDefinition, LocationDecoder, LocationEncoder> {
public:
    explicit LocationStore(const cache::Cache& cache)
        : LocationStore(std::make_shared<definition::DefinitionArchive>(cache)) {}

    explicit LocationStore(std::shared_ptr<definition::DefinitionArchive> archive)
        : IndexedDefinitionStore(std::move(archive), "loc.dat", "loc.idx", "location") {}
};

}
