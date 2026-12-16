#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/npc/NpcDecoder.h"
#include "definition/npc/NpcEncoder.h"

namespace eld::npc {

class NpcStore : public definition::IndexedDefinitionStore<NpcDefinition, NpcDecoder, NpcEncoder> {
public:
    explicit NpcStore(const cache::Cache& cache)
        : NpcStore(std::make_shared<definition::DefinitionArchive>(cache)) {}

    explicit NpcStore(std::shared_ptr<definition::DefinitionArchive> archive)
        : IndexedDefinitionStore(std::move(archive), "npc.dat", "npc.idx", "NPC") {}
};

}
