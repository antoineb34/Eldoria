#pragma once

#include <cstdint>
#include <span>

#include "definition/npc/NpcDefinition.h"

namespace eld::npc {

class NpcDecoder {
public:
  NpcDefinition decode(std::span<const std::uint8_t> payload) const;
};

} // namespace eld::npc
