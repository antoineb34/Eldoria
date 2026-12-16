#pragma once

#include <cstdint>
#include <span>

#include "definition/message/MessageDefinition.h"

namespace eld::message {

class MessageDecoder {
public:
  MessageDefinition decode(std::span<const std::uint8_t> payload) const;
};

} // namespace eld::message
