#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/message/MessageDecoder.h"
#include "definition/message/MessageEncoder.h"

namespace eld::message {

class MessageStore : public definition::IndexedDefinitionStore<MessageDefinition, MessageDecoder, MessageEncoder> {
public:
    explicit MessageStore(const cache::Cache& cache, std::shared_ptr<const archive::Archive> snapshot = {})
        : IndexedDefinitionStore(cache, std::move(snapshot), "mes.dat", "mes.idx", "message") {}
};

}
