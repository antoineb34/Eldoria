#pragma once

#include <cstdint>
#include <span>

#include "definition/varp/VarpDefinition.h"

namespace eld::varp {

class VarpDecoder {
public:
  VarpDefinition decode(std::span<const std::uint8_t> payload) const;
};

} // namespace eld::varp
