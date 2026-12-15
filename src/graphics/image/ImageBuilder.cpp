#include "image/ImageBuilder.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace eld::graphics {

RgbaImage ImageBuilder::build(const assets::image::IndexedImage& image, std::uint16_t frameId) const {
    using assets::image::PixelOrder;
    const auto& frame = image.frames.at(frameId);
    const auto count = std::uint64_t{image.canvasWidth} * image.canvasHeight;
    if (count == 0 || count > std::numeric_limits<std::size_t>::max() / sizeof(Rgba) ||
        frame.width == 0 || frame.height == 0 ||
        frame.offsetX + frame.width > image.canvasWidth || frame.offsetY + frame.height > image.canvasHeight ||
        frame.indices.size() != std::size_t{frame.width} * frame.height ||
        (frame.order != PixelOrder::RowMajor && frame.order != PixelOrder::ColumnMajor)) {
        throw std::invalid_argument("Invalid indexed image frame dimensions, offsets or packing order");
    }
    if (image.transparentIndex != 0 || image.palette.empty() ||
        image.palette.size() > assets::image::MaxIndexedImagePaletteSize || image.palette.front() != 0 ||
        std::ranges::any_of(image.palette, [](std::uint32_t rgb) { return rgb > 0xffffff; })) {
        throw std::invalid_argument("Invalid indexed image palette or transparent index");
    }

    RgbaImage result{image.canvasWidth, image.canvasHeight,
        std::vector<Rgba>(static_cast<std::size_t>(count))};
    const bool rows = frame.order == PixelOrder::RowMajor;
    for (std::size_t i = 0; i < frame.indices.size(); ++i) {
        const auto index = frame.indices[i];
        if (index >= image.palette.size()) {
            throw std::invalid_argument("Indexed image pixel is outside the palette");
        }
        if (index == image.transparentIndex) {
            continue;
        }
        const auto rgb = image.palette[index];
        const auto x = rows ? i % frame.width : i / frame.height;
        const auto y = rows ? i / frame.width : i % frame.height;
        result.pixels[(frame.offsetY + y) * result.width + frame.offsetX + x] = {
            static_cast<std::uint8_t>(rgb >> 16), static_cast<std::uint8_t>(rgb >> 8),
            static_cast<std::uint8_t>(rgb), 255
        };
    }
    return result;
}

}
