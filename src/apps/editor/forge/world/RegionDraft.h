#pragma once

#include <memory>

#include "region/Region.h"

namespace eld::forge {

struct RegionDraft {
    std::shared_ptr<const assets::region::Region> base;
    assets::region::Region region;
};

}
