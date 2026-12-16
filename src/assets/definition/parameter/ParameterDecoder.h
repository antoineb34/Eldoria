#pragma once

#include <cstdint>
#include <span>

#include "definition/parameter/ParameterDefinition.h"

namespace eld::parameter {

class ParameterDecoder {
public:
  ParameterDefinition decode(std::span<const std::uint8_t> payload) const;
};

} // namespace eld::parameter
