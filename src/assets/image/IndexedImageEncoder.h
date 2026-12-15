#pragma once

#include "image/IndexedImage.h"

namespace eld::assets::image {

struct IndexedImagePayloads {
    // The two-byte pointer at the start of data addresses index at byte zero.
    std::vector<std::uint8_t> data;
    std::vector<std::uint8_t> index;

    bool operator==(const IndexedImagePayloads&) const = default;
};

class IndexedImageEncoder {
public:
    IndexedImagePayloads encode(const IndexedImage& image) const;
};

}
