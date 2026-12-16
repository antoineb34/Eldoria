#pragma once

#include <cstdint>
#include <span>

#include "definition/location/LocationDefinition.h"

namespace eld::location {

class LocationDecoder {
public:
  LocationDefinition decode(std::span<const std::uint8_t> payload) const;
};

} // namespace eld::location
