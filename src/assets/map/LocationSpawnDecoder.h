#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "region/RegionData.h"

namespace eld::map {

class LocationSpawnDecoder {
public:
  std::vector<eld::region::RegionData::Location> decode(std::span<const std::uint8_t> payload) const;
};

} // namespace eld::map
