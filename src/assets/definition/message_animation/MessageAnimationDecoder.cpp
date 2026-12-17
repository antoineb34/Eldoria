#include "definition/message_animation/MessageAnimationDecoder.h"

#include <cstdint>
#include <span>
#include <stdexcept>

#include "binary/ByteReader.h"

namespace eld::message_animation {

MessageAnimationDefinition
MessageAnimationDecoder::decode(std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout) const {
  eld::binary::ByteReader reader(payload);
    if (layout) layout->clear();

  if (reader.readU8() != 0 || !reader.atEnd()) {
    throw std::runtime_error("Invalid message-animation payload");
  }

  if (layout) layout->opcode(0, "Terminator", 0, 1);
  return {};
}

} // namespace eld::message_animation
