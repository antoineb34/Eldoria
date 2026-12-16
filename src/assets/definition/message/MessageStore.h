#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/message/MessageDecoder.h"
#include "definition/message/MessageEncoder.h"

namespace eld::message {

class MessageStore : public definition::IndexedDefinitionStore<MessageDefinition, MessageDecoder, MessageEncoder> {
public:
    explicit MessageStore(const cache::Cache& cache)
        : MessageStore(std::make_shared<definition::DefinitionArchive>(cache)) {}

    explicit MessageStore(std::shared_ptr<definition::DefinitionArchive> archive)
        : IndexedDefinitionStore(std::move(archive), "mes.dat", "mes.idx", "message") {}
};

}
