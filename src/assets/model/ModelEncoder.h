#pragma once

#include <cstdint>
#include <vector>

#include "model/NativeModel.h"

namespace eld::model {

class ModelEncoder {
public:
    // Encodes the uncompressed native payload. Cache publication assigns the native file ID.
    // Throws std::invalid_argument when a field cannot be represented.
    std::vector<std::uint8_t> encode(const NativeModel& data) const;
};

}
