#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/item/ItemDecoder.h"
#include "definition/item/ItemEncoder.h"

namespace eld::item {

class ItemStore : public definition::IndexedDefinitionStore<ItemDefinition, ItemDecoder, ItemEncoder> {
public:
    explicit ItemStore(const cache::Cache& cache)
        : ItemStore(std::make_shared<definition::DefinitionArchive>(cache)) {}

    explicit ItemStore(std::shared_ptr<definition::DefinitionArchive> archive)
        : IndexedDefinitionStore(std::move(archive), "obj.dat", "obj.idx", "item") {}
};

}
