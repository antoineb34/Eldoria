#pragma once

#include <cstdint>
#include <vector>

#include "definition/sequence/SequenceDefinition.h"

namespace eld::sequence {

class SequenceEncoder {
public:
    // Encodes one sequence definition record. The archive table supplies its ID.
    std::vector<std::uint8_t> encode(const SequenceDefinition& data) const;
};

}
