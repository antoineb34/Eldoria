#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/identity_kit/IdentityKitDecoder.h"
#include "definition/identity_kit/IdentityKitEncoder.h"

namespace eld::identity_kit {

class IdentityKitStore : public definition::IndexedDefinitionStore<IdentityKitDefinition, IdentityKitDecoder, IdentityKitEncoder> {
public:
    explicit IdentityKitStore(const cache::Cache& cache, std::shared_ptr<const archive::Archive> snapshot = {})
        : IndexedDefinitionStore(cache, std::move(snapshot), "idk.dat", "idk.idx", "identity-kit") {}
};

}
