#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/identity_kit/IdentityKitDecoder.h"
#include "definition/identity_kit/IdentityKitEncoder.h"

namespace eld::identity_kit {

class IdentityKitStore : public definition::IndexedDefinitionStore<IdentityKitDefinition, IdentityKitDecoder, IdentityKitEncoder> {
public:
    explicit IdentityKitStore(const cache::Cache& cache)
        : IdentityKitStore(std::make_shared<definition::DefinitionArchive>(cache)) {}

    explicit IdentityKitStore(std::shared_ptr<definition::DefinitionArchive> archive)
        : IndexedDefinitionStore(std::move(archive), "idk.dat", "idk.idx", "identity-kit") {}
};

}
