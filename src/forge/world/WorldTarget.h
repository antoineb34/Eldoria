#pragma once

#include <vector>

#include "region/Region.h"

namespace eld::forge {

struct WorldTarget {
    std::vector<assets::region::RegionId> regions;
    bool operator==(const WorldTarget&) const = default;
};

}
