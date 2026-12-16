#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/message_animation/MessageAnimationDecoder.h"
#include "definition/message_animation/MessageAnimationEncoder.h"

namespace eld::message_animation {

class MessageAnimationStore : public definition::IndexedDefinitionStore<MessageAnimationDefinition, MessageAnimationDecoder, MessageAnimationEncoder> {
public:
    explicit MessageAnimationStore(const cache::Cache& cache)
        : MessageAnimationStore(std::make_shared<definition::DefinitionArchive>(cache)) {}

    explicit MessageAnimationStore(std::shared_ptr<definition::DefinitionArchive> archive)
        : IndexedDefinitionStore(std::move(archive), "mesanim.dat", "mesanim.idx", "message-animation") {}
};

}
