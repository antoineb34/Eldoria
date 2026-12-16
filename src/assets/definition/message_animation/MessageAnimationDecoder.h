#pragma once

#include <cstdint>
#include <span>

#include "definition/message_animation/MessageAnimationDefinition.h"

namespace eld::message_animation {

class MessageAnimationDecoder {
public:
  MessageAnimationDefinition decode(std::span<const std::uint8_t> payload) const;
};

} // namespace eld::message_animation
