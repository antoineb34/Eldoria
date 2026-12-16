#pragma once

#include "definition/IndexedDefinitionStore.h"
#include "definition/message_animation/MessageAnimationDecoder.h"
#include "definition/message_animation/MessageAnimationEncoder.h"

namespace eld::message_animation {

class MessageAnimationStore : public definition::IndexedDefinitionStore<MessageAnimationDefinition, MessageAnimationDecoder, MessageAnimationEncoder> {
public:
    explicit MessageAnimationStore(const cache::Cache& cache, std::shared_ptr<const archive::Archive> snapshot = {})
        : IndexedDefinitionStore(cache, std::move(snapshot), "mesanim.dat", "mesanim.idx", "message-animation") {}
};

}
