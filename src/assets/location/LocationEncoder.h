#pragma once

#include <cstdint>
#include <vector>

#include "location/LocationData.h"

namespace eld::location {

class LocationEncoder {
public:
  std::vector<std::uint8_t> encode(const LocationData &location) const;
};

} // namespace eld::location
