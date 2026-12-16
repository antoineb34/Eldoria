#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/varp/VarpDecoder.h"
#include "definition/varp/VarpEncoder.h"

namespace eld::varp {

class VarpStore : public definition::IndexedDefinitionStore<VarpDefinition, VarpDecoder, VarpEncoder> {
public:
    explicit VarpStore(const cache::Cache& cache)
        : VarpStore(std::make_shared<definition::DefinitionArchive>(cache)) {}

    explicit VarpStore(std::shared_ptr<definition::DefinitionArchive> archive)
        : IndexedDefinitionStore(std::move(archive), "varp.dat", "varp.idx", "varp") {}
};

}
