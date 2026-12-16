#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/sequence/SequenceDecoder.h"
#include "definition/sequence/SequenceEncoder.h"

namespace eld::sequence {

class SequenceStore : public definition::IndexedDefinitionStore<SequenceDefinition, SequenceDecoder, SequenceEncoder> {
public:
    explicit SequenceStore(const cache::Cache& cache)
        : SequenceStore(std::make_shared<definition::DefinitionArchive>(cache)) {}

    explicit SequenceStore(std::shared_ptr<definition::DefinitionArchive> archive)
        : IndexedDefinitionStore(std::move(archive), "seq.dat", "seq.idx", "sequence") {}
};

}
