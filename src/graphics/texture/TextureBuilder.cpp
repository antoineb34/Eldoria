#include "TextureBuilder.h"

#include <limits>
#include <stdexcept>
#include <utility>

namespace eld::graphics {

std::shared_ptr<const render::Texture> TextureBuilder::build(const texture::NativeImage& image,
                                                              std::uint16_t frameId) const {
    const auto& frame = image.frames.at(frameId);
    const std::uint64_t pixels = std::uint64_t{image.canvasWidth} * image.canvasHeight;
    if (pixels == 0 || pixels > std::numeric_limits<std::size_t>::max() / 4 ||
        frame.width == 0 || frame.height == 0 ||
        frame.offsetX + frame.width > image.canvasWidth ||
        frame.offsetY + frame.height > image.canvasHeight ||
        frame.indices.size() != std::size_t{frame.width} * frame.height ||
        (frame.order != texture::PixelOrder::RowMajor && frame.order != texture::PixelOrder::ColumnMajor)) {
        throw std::invalid_argument("Invalid native image frame for texture building");
    }

    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(pixels) * 4);
    for (std::size_t i = 0; i < frame.indices.size(); ++i) {
        const auto paletteIndex = frame.indices[i];
        if (paletteIndex == 0) {
            continue;
        }
        const auto rgb = image.palette.at(paletteIndex);
        const auto rowMajor = frame.order == texture::PixelOrder::RowMajor;
        const auto x = rowMajor ? i % frame.width : i / frame.height;
        const auto y = rowMajor ? i / frame.width : i % frame.height;
        const auto j = ((frame.offsetY + y) * image.canvasWidth + frame.offsetX + x) * 4;
        rgba[j] = static_cast<std::uint8_t>(rgb >> 16);
        rgba[j + 1] = static_cast<std::uint8_t>(rgb >> 8);
        rgba[j + 2] = static_cast<std::uint8_t>(rgb);
        rgba[j + 3] = 255;
    }
    return render::Texture::create(image.canvasWidth, image.canvasHeight, std::move(rgba));
}

}
