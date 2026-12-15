#pragma once

#include <cstdint>
#include <span>

#include "RegionData.h"

namespace eld::region {

class RegionDecoder {
public:
    RegionData decode(std::uint16_t id,
                      std::span<const std::uint8_t> terrain,
                      std::span<const std::uint8_t> locations) const;
};

}
