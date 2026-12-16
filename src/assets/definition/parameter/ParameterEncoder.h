#pragma once

#include <cstdint>
#include <vector>

#include "definition/parameter/ParameterDefinition.h"

namespace eld::parameter {

class ParameterEncoder {
public:
    std::vector<std::uint8_t> encode(const ParameterDefinition& definition) const;
};

}
