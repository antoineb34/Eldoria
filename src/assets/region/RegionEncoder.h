#pragma once

#include <cstdint>
#include <vector>

#include "RegionData.h"

namespace eld::region {

class RegionEncoder {
public:
    struct Payloads {
        std::vector<std::uint8_t> terrain;
        std::vector<std::uint8_t> locations;
    };

    Payloads encode(const RegionData& region) const;
};

}
