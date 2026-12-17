#pragma once
#include "binary/BinaryLayout.h"

#include <cstdint>
#include <span>

#include "definition/sequence/SequenceDefinition.h"

namespace eld::sequence {

class SequenceDecoder {
public:
    SequenceDefinition decode(
        std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout = nullptr
    ) const;
};

}
