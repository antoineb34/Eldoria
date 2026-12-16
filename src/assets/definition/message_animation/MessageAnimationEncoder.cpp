#include "definition/message_animation/MessageAnimationEncoder.h"

namespace eld::message_animation {

std::vector<std::uint8_t> MessageAnimationEncoder::encode(const MessageAnimationDefinition&) const {
    // Native records observed for this family contain only the terminator.
    return {0};
}

}
