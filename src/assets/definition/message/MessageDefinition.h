#pragma once

#include <cstdint>

namespace eld::message {

struct MessageDefinition {
  bool operator==(const MessageDefinition&) const = default;
};

} // namespace eld::message
