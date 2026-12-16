#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace eld::assets::image {

inline constexpr std::size_t MaxIndexedImagePaletteSize = 255;
inline constexpr std::size_t MaxIndexedImageMemberSize = 0xffffff;

enum class PixelOrder : std::uint8_t {
    RowMajor = 0,
    ColumnMajor = 1
};

struct IndexedImageFrame {
    std::uint8_t offsetX = 0;
    std::uint8_t offsetY = 0;
    std::uint16_t width = 0;
    std::uint16_t height = 0;
    PixelOrder order = PixelOrder::RowMajor;
    // One palette index per frame pixel, in the stored order.
    std::vector<std::uint8_t> indices;

    bool operator==(const IndexedImageFrame&) const = default;
};

struct IndexedImage {
    std::uint16_t canvasWidth = 0;
    std::uint16_t canvasHeight = 0;
    // Entry zero is the implicit transparent entry. Other entries are opaque RGB24.
    std::vector<std::uint32_t> palette;
    std::vector<IndexedImageFrame> frames;
    std::uint8_t transparentIndex = 0;

    bool operator==(const IndexedImage&) const = default;
};

}
