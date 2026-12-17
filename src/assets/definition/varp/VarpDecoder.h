#pragma once
#include "binary/BinaryLayout.h"

#include <cstdint>
#include <span>

#include "definition/varp/VarpDefinition.h"

namespace eld::varp {

class VarpDecoder {
public:
  VarpDefinition decode(std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout = nullptr) const;
};

} // namespace eld::varp
