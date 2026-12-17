#pragma once
#include "binary/BinaryLayout.h"

#include <cstdint>
#include <span>

#include "definition/floor/FloorDefinition.h"

namespace eld::floor {

class FloorDecoder {
public:
  FloorDefinition decode(std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout = nullptr) const;
};

} // namespace eld::floor
