#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/sequence/SequenceDecoder.h"
#include "definition/sequence/SequenceEncoder.h"

namespace eld::sequence {

class SequenceStore : public definition::IndexedDefinitionStore<SequenceDefinition, SequenceDecoder, SequenceEncoder> {
public:
    explicit SequenceStore(const cache::Cache& cache, std::shared_ptr<const archive::Archive> snapshot = {})
        : IndexedDefinitionStore(cache, std::move(snapshot), "seq.dat", "seq.idx", "sequence") {}
};

}
