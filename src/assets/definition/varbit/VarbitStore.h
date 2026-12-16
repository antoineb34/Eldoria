#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/varbit/VarbitDecoder.h"
#include "definition/varbit/VarbitEncoder.h"

namespace eld::varbit {

class VarbitStore : public definition::IndexedDefinitionStore<VarbitDefinition, VarbitDecoder, VarbitEncoder> {
public:
    explicit VarbitStore(const cache::Cache& cache, std::shared_ptr<const archive::Archive> snapshot = {})
        : IndexedDefinitionStore(cache, std::move(snapshot), "varbit.dat", "varbit.idx", "varbit") {}
};

}
