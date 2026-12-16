#pragma once

#include <cstdint>
#include <span>

#include "sequence/SequenceDefinition.h"

namespace eld::sequence {

class SequenceDecoder {
public:
    SequenceDefinition decode(
        std::span<const std::uint8_t> payload
    ) const;
};

}
