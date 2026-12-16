#pragma once

#include <cstdint>
#include <span>

#include "definition/varbit/VarbitDefinition.h"

namespace eld::varbit {

class VarbitDecoder {
public:
  VarbitDefinition decode(std::span<const std::uint8_t> payload) const;
};

} // namespace eld::varbit
