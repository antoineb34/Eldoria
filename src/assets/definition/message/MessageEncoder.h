#pragma once

#include <cstdint>
#include <vector>

#include "definition/message/MessageDefinition.h"

namespace eld::message {

class MessageEncoder {
public:
    std::vector<std::uint8_t> encode(const MessageDefinition& definition) const;
};

}
