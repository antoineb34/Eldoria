#pragma once
#include "binary/BinaryLayout.h"

#include <cstdint>
#include <span>

#include "definition/parameter/ParameterDefinition.h"

namespace eld::parameter {

class ParameterDecoder {
public:
  ParameterDefinition decode(std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout = nullptr) const;
};

} // namespace eld::parameter
