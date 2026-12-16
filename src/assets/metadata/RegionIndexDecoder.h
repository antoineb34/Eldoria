#pragma once

#include <cstdint>
#include <span>

#include "metadata/RegionIndex.h"

namespace eld::assets::metadata {

class RegionIndexDecoder {
public:
    RegionIndex decode(
        std::span<const std::uint8_t> payload
    ) const;
};

}