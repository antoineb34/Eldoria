#pragma once
#include "binary/BinaryLayout.h"

#include <cstdint>
#include <span>

#include "definition/message/MessageDefinition.h"

namespace eld::message {

class MessageDecoder {
public:
  MessageDefinition decode(std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout = nullptr) const;
};

} // namespace eld::message
