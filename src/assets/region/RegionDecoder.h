#pragma once

#include <cstdint>
#include <span>

#include "Region.h"

namespace eld::assets::region {

class RegionDecoder {
public:
    Region decode(RegionId id,
                      std::span<const std::uint8_t> terrain,
                      std::span<const std::uint8_t> locations) const;
private:
    friend class RegionEncoder;
    static Region decodeTerrain(std::span<const std::uint8_t> payload, RegionId id);
};

}
