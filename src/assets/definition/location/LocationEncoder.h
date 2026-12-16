#pragma once

#include <cstdint>
#include <vector>

#include "definition/location/LocationDefinition.h"

namespace eld::location {

class LocationEncoder {
public:
  std::vector<std::uint8_t> encode(const LocationDefinition &location) const;
};

} // namespace eld::location
