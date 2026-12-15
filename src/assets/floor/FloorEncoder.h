#pragma once

#include <cstdint>
#include <vector>

#include "floor/FloorData.h"

namespace eld::floor {

class FloorEncoder {
public:
  // The definition table supplies the record ID.
  std::vector<std::uint8_t> encode(const FloorData &floor) const;
};

} // namespace eld::floor
