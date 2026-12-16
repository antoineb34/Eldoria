#pragma once

#include <cstdint>
#include <vector>

#include "definition/varp/VarpDefinition.h"

namespace eld::varp {

class VarpEncoder {
public:
    std::vector<std::uint8_t> encode(const VarpDefinition& definition) const;
};

}
