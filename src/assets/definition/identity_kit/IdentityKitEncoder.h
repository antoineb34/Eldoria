#pragma once

#include <cstdint>
#include <vector>

#include "definition/identity_kit/IdentityKitDefinition.h"

namespace eld::identity_kit {

class IdentityKitEncoder {
public:
    std::vector<std::uint8_t> encode(const IdentityKitDefinition& definition) const;
};

}
