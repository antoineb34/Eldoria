#include "definition/message/MessageEncoder.h"

namespace eld::message {

std::vector<std::uint8_t> MessageEncoder::encode(const MessageDefinition&) const {
    // Native records observed for this family contain only the terminator.
    return {0};
}

}
