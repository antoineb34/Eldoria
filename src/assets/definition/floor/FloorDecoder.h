#pragma once

#include <cstdint>
#include <span>

#include "definition/floor/FloorDefinition.h"

namespace eld::floor {

class FloorDecoder {
public:
  FloorDefinition decode(std::span<const std::uint8_t> payload) const;
};

} // namespace eld::floor
