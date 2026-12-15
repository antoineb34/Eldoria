#pragma once

#include "texture/NativeImage.h"

namespace eld::texture {

struct NativeImagePayloads {
    // The two-byte pointer at the start of data addresses index at byte zero.
    std::vector<std::uint8_t> data;
    std::vector<std::uint8_t> index;

    bool operator==(const NativeImagePayloads&) const = default;
};

class ImageEncoder {
public:
    NativeImagePayloads encode(const NativeImage& image) const;
};

}
