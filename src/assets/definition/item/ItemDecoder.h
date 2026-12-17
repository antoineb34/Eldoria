#pragma once
#include "binary/BinaryLayout.h"

#include <cstdint>
#include <span>

#include "definition/item/ItemDefinition.h"

namespace eld::item {

class ItemDecoder {
public:
  ItemDefinition decode(std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout = nullptr) const;
};

} // namespace eld::item
