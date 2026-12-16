#pragma once

#include <cstdint>
#include <vector>

#include "metadata/RegionIndex.h"

namespace eld::assets::metadata {

class RegionIndexEncoder {
public:
    // Write native records in the supplied order.
    std::vector<std::uint8_t> encode(const RegionIndex& index) const;
};

} // namespace eld::assets::metadata
