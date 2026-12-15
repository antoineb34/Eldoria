#pragma once

#include <cstdint>
#include <span>

#include "region/RegionData.h"

namespace eld::map {

class TerrainDecoder {
public:
    eld::region::RegionData decode(
        std::span<const std::uint8_t> payload,
        std::uint16_t regionId
    ) const;
};

}
