#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/npc/NpcDecoder.h"
#include "definition/npc/NpcEncoder.h"

namespace eld::npc {

class NpcStore : public definition::IndexedDefinitionStore<NpcDefinition, NpcDecoder, NpcEncoder> {
public:
    explicit NpcStore(const cache::Cache& cache, std::shared_ptr<const archive::Archive> snapshot = {})
        : IndexedDefinitionStore(cache, std::move(snapshot), "npc.dat", "npc.idx", "NPC") {}
};

}
