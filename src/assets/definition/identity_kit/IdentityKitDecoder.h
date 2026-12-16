#pragma once

#include <cstdint>
#include <span>

#include "definition/identity_kit/IdentityKitDefinition.h"

namespace eld::identity_kit {

class IdentityKitDecoder {
public:
  IdentityKitDefinition decode(std::span<const std::uint8_t> payload) const;
};

} // namespace eld::identity_kit
