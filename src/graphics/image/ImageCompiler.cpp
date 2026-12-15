#include "image/ImageCompiler.h"

#include <limits>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace eld::graphics {

assets::image::IndexedImage ImageCompiler::compile(const RgbaImage& image, const ImageCompileOptions& options) const {
    if (options.palette != PalettePolicy::Exact ||
        (options.transparentRgb != TransparentRgbPolicy::Reject &&
         options.transparentRgb != TransparentRgbPolicy::Discard)) {
        throw ImageCompileError(ImageCompileErrorKind::Policy, "Unsupported image compilation policy");
    }
    constexpr auto MaxDimension = std::numeric_limits<std::uint16_t>::max();
    if (image.width == 0 || image.height == 0 || image.width > MaxDimension || image.height > MaxDimension) {
        throw ImageCompileError(ImageCompileErrorKind::Dimensions, "Image dimensions are outside the native range");
    }
    const auto pixels = std::uint64_t{image.width} * image.height;
    if (pixels > assets::image::MaxIndexedImageMemberSize - 2 || pixels != image.pixels.size()) {
        throw ImageCompileError(ImageCompileErrorKind::PixelCount, "Image pixel count exceeds the native member size or does not match its dimensions");
    }

    const auto width = static_cast<std::uint16_t>(image.width);
    const auto height = static_cast<std::uint16_t>(image.height);
    assets::image::IndexedImage native{width, height, {0}, {}};
    assets::image::IndexedImageFrame frame{0, 0, width, height, assets::image::PixelOrder::RowMajor, {}};
    frame.indices.reserve(static_cast<std::size_t>(pixels));
    std::unordered_map<std::uint32_t, std::uint8_t> opaque;
    for (const auto pixel : image.pixels) {
        if (pixel.alpha == 0) {
            if (options.transparentRgb == TransparentRgbPolicy::Reject && (pixel.red || pixel.green || pixel.blue)) {
                throw ImageCompileError(ImageCompileErrorKind::TransparentRgb,
                                        "Native transparent pixels cannot retain hidden RGB");
            }
            frame.indices.push_back(0);
            continue;
        }
        if (pixel.alpha != 255) {
            throw ImageCompileError(ImageCompileErrorKind::Alpha, "Native images cannot represent partial alpha");
        }
        const auto rgb = std::uint32_t{pixel.red} << 16 | std::uint32_t{pixel.green} << 8 | pixel.blue;
        const auto nextIndex = static_cast<std::uint8_t>(native.palette.size());
        const auto [entry, inserted] = opaque.try_emplace(rgb, nextIndex);
        if (inserted) {
            if (native.palette.size() == assets::image::MaxIndexedImagePaletteSize) {
                throw ImageCompileError(ImageCompileErrorKind::Palette, "Image exceeds the native palette capacity of 254 opaque colors");
            }
            native.palette.push_back(rgb);
        }
        frame.indices.push_back(entry->second);
    }
    native.frames.push_back(std::move(frame));
    return native;
}

}
