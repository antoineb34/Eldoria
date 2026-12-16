#pragma once

#include <cstdint>
#include <vector>

#include "definition/item/ItemDefinition.h"

namespace eld::item {

class ItemEncoder {
public:
    std::vector<std::uint8_t> encode(const ItemDefinition& definition) const;
};

}
