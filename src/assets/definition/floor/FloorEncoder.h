#pragma once

#include <cstdint>
#include <vector>

#include "definition/floor/FloorDefinition.h"

namespace eld::floor {

class FloorEncoder {
public:
  // The definition table supplies the record ID.
  std::vector<std::uint8_t> encode(const FloorDefinition &floor) const;
};

} // namespace eld::floor
