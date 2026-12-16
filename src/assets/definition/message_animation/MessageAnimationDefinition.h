#pragma once

#include <cstdint>

namespace eld::message_animation {

struct MessageAnimationDefinition {
  bool operator==(const MessageAnimationDefinition&) const = default;
};

} // namespace eld::message_animation
