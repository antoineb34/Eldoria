#pragma once

#include <cstdint>
#include <vector>

#include "definition/varbit/VarbitDefinition.h"

namespace eld::varbit {

class VarbitEncoder {
public:
    std::vector<std::uint8_t> encode(const VarbitDefinition& definition) const;
};

}
