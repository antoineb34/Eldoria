#pragma once

#include <optional>
#include <span>

#include "image/IndexedImage.h"

namespace eld::assets::image {

struct IndexedImagePayloads {
    // The two-byte pointer at the start of data addresses the metadata in index.
    std::vector<std::uint8_t> data;
    std::vector<std::uint8_t> index;

    bool operator==(const IndexedImagePayloads&) const = default;
};

class IndexedImageEncoder {
public:
    IndexedImagePayloads encode(const IndexedImage& image) const;

    IndexedImagePayloads encode(
        const IndexedImage& image,
        std::span<const std::uint8_t> sharedIndex,
        std::optional<std::span<const std::uint8_t>> previousData = std::nullopt
    ) const;
};

}
