#pragma once

#include <cstdint>
#include <set>
#include <vector>

#include "world/region/Region.h"

namespace eld::world {

struct RegionUpdate {
    std::vector<Region> regions;
    std::set<std::uint16_t> scenery;
    std::set<std::uint16_t> terrain;
};

}
