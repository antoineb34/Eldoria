#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/item/ItemDecoder.h"
#include "definition/item/ItemEncoder.h"

namespace eld::item {

class ItemStore : public definition::IndexedDefinitionStore<ItemDefinition, ItemDecoder, ItemEncoder> {
public:
    explicit ItemStore(const cache::Cache& cache, std::shared_ptr<const archive::Archive> snapshot = {})
        : IndexedDefinitionStore(cache, std::move(snapshot), "obj.dat", "obj.idx", "item") {}
};

}
