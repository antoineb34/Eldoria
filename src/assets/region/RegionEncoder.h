#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "Region.h"

namespace eld::assets::region {

struct RegionPayloads {
    std::vector<std::uint8_t> terrain;
    std::vector<std::uint8_t> locations;
};

class RegionEncoder {
public:

    RegionPayloads encode(const Region& region) const;
    RegionPayloads encode(std::span<const std::uint8_t> originalTerrain, const Region& region) const;
};

}
