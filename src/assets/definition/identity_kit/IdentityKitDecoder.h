#pragma once
#include "binary/BinaryLayout.h"

#include <cstdint>
#include <span>

#include "definition/identity_kit/IdentityKitDefinition.h"

namespace eld::identity_kit {

class IdentityKitDecoder {
public:
  IdentityKitDefinition decode(std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout = nullptr) const;
};

} // namespace eld::identity_kit
