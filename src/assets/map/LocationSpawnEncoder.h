#pragma once

#include <cstdint>
#include <vector>

#include "region/RegionData.h"

namespace eld::map {

class LocationSpawnEncoder {
public:
  // Placements are ordered by ID, then by packed plane, X and Y.
  // Placements at the same ID and position retain their input order.
  std::vector<std::uint8_t> encode(const std::vector<eld::region::RegionData::Location>& spawns) const;
};

} // namespace eld::map
