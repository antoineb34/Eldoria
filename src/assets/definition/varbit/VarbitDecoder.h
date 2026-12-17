#pragma once
#include "binary/BinaryLayout.h"

#include <cstdint>
#include <span>

#include "definition/varbit/VarbitDefinition.h"

namespace eld::varbit {

class VarbitDecoder {
public:
  VarbitDefinition decode(std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout = nullptr) const;
};

} // namespace eld::varbit
