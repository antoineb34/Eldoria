#pragma once

#include <cstdint>
#include <vector>

#include "definition/npc/NpcDefinition.h"

namespace eld::npc {

class NpcEncoder {
public:
    std::vector<std::uint8_t> encode(const NpcDefinition& definition) const;
};

}
