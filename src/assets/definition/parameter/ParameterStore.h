#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/parameter/ParameterDecoder.h"
#include "definition/parameter/ParameterEncoder.h"

namespace eld::parameter {

class ParameterStore : public definition::IndexedDefinitionStore<ParameterDefinition, ParameterDecoder, ParameterEncoder> {
public:
    explicit ParameterStore(const cache::Cache& cache, std::shared_ptr<const archive::Archive> snapshot = {})
        : IndexedDefinitionStore(cache, std::move(snapshot), "param.dat", "param.idx", "parameter") {}
};

}
