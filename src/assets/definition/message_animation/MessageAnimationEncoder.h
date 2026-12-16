#pragma once

#include <cstdint>
#include <vector>

#include "definition/message_animation/MessageAnimationDefinition.h"

namespace eld::message_animation {

class MessageAnimationEncoder {
public:
    std::vector<std::uint8_t> encode(const MessageAnimationDefinition& definition) const;
};

}
