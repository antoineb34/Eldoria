#pragma once

#include <cstdint>
#include <span>

#include "definition/item/ItemDefinition.h"

namespace eld::item {

class ItemDecoder {
public:
  ItemDefinition decode(std::span<const std::uint8_t> payload) const;
};

} // namespace eld::item
