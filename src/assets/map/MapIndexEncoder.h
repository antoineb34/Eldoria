#pragma once

#include <cstdint>
#include <vector>

#include "map/MapIndexData.h"

namespace eld::map {

class MapIndexEncoder {
public:
    // Write native records in the supplied order.
    std::vector<std::uint8_t> encode(const MapIndexData& index) const;
};

} // namespace eld::map
