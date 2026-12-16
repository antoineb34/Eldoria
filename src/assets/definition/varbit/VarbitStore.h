#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/varbit/VarbitDecoder.h"
#include "definition/varbit/VarbitEncoder.h"

namespace eld::varbit {

class VarbitStore : public definition::IndexedDefinitionStore<VarbitDefinition, VarbitDecoder, VarbitEncoder> {
public:
    explicit VarbitStore(const cache::Cache& cache)
        : VarbitStore(std::make_shared<definition::DefinitionArchive>(cache)) {}

    explicit VarbitStore(std::shared_ptr<definition::DefinitionArchive> archive)
        : IndexedDefinitionStore(std::move(archive), "varbit.dat", "varbit.idx", "varbit") {}
};

}
