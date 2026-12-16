#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/parameter/ParameterDecoder.h"
#include "definition/parameter/ParameterEncoder.h"

namespace eld::parameter {

class ParameterStore : public definition::IndexedDefinitionStore<ParameterDefinition, ParameterDecoder, ParameterEncoder> {
public:
    explicit ParameterStore(const cache::Cache& cache)
        : ParameterStore(std::make_shared<definition::DefinitionArchive>(cache)) {}

    explicit ParameterStore(std::shared_ptr<definition::DefinitionArchive> archive)
        : IndexedDefinitionStore(std::move(archive), "param.dat", "param.idx", "parameter") {}
};

}
