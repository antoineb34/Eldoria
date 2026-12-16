#include "image/ImageCompiler.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>

#include "image/IndexedImageEncoder.h"

namespace eld::graphics {
namespace {

using namespace assets::image;
using Error = ImageCompileErrorKind;

std::uint32_t rgb(Rgba pixel) {
    return std::uint32_t{pixel.red} << 16 | std::uint32_t{pixel.green} << 8 | pixel.blue;
}

int distance(std::uint32_t first, std::uint32_t second) {
    const int r = int(first >> 16) - int(second >> 16);
    const int g = int((first >> 8) & 255) - int((second >> 8) & 255);
    const int b = int(first & 255) - int(second & 255);
    return r * r + g * g + b * b;
}

std::size_t address(const IndexedImageFrame& frame, std::size_t x, std::size_t y) {
    return frame.order == PixelOrder::RowMajor ? y * frame.width + x : x * frame.height + y;
}

}

ImageCompilation ImageCompiler::compile(const RgbaImage& source, const ImageCompileOptions& options) const {
    constexpr auto MaxDimension = std::numeric_limits<std::uint16_t>::max();
    if (!source.width || !source.height || source.width > MaxDimension || source.height > MaxDimension) {
        throw ImageCompileError(Error::Dimensions, "Image dimensions are outside the native range");
    }
    const auto pixels = std::uint64_t{source.width} * source.height;
    if (pixels > MaxIndexedImageMemberSize - 2 || pixels != source.pixels.size()) {
        throw ImageCompileError(Error::PixelCount, "Image pixel count is invalid or exceeds the native size");
    }
    if ((options.palette != PalettePolicy::Exact && options.palette != PalettePolicy::Quantize) ||
        (options.transparentRgb != TransparentRgbPolicy::Reject && options.transparentRgb != TransparentRgbPolicy::Discard) ||
        (options.original && options.layout) ||
        (options.alphaThreshold && *options.alphaThreshold == 0) ||
        (options.order && *options.order != PixelOrder::RowMajor && *options.order != PixelOrder::ColumnMajor)) {
        throw ImageCompileError(Error::Policy, "Unsupported image compilation policy");
    }

    ImageCompilation result;
    const auto width = static_cast<std::uint16_t>(source.width);
    const auto height = static_cast<std::uint16_t>(source.height);
    auto& image = result.image;
    const IndexedImageFrame* previous = nullptr;
    if (options.original) {
        IndexedImageEncoder{}.encode(*options.original);
        if (options.frame >= options.original->frames.size() ||
            (!options.preservePalette && options.original->frames.size() != 1)) {
            throw ImageCompileError(Error::Policy, "Requested frame or palette policy is incompatible with the layout");
        }
        image = *options.original;
        previous = &options.original->frames[options.frame];
        if (width != previous->width) result.layoutChanges.emplace_back("frame_width");
        if (height != previous->height) result.layoutChanges.emplace_back("frame_height");
        if (previous->offsetX + width > image.canvasWidth || previous->offsetY + height > image.canvasHeight) {
            if (!options.resizeCanvas || previous->offsetX + width > MaxDimension ||
                previous->offsetY + height > MaxDimension) {
                throw ImageCompileError(Error::Dimensions, "Edited frame exceeds its original canvas");
            }
            image.canvasWidth = std::max<int>(image.canvasWidth, previous->offsetX + width);
            image.canvasHeight = std::max<int>(image.canvasHeight, previous->offsetY + height);
            result.layoutChanges.emplace_back("canvas");
        }
    } else {
        if (options.frame != 0) throw ImageCompileError(Error::Policy, "New image has only frame zero");
        const auto layout = options.layout.value_or(ImageFrameLayout{width, height, 0, 0});
        if (layout.offsetX + width > layout.canvasWidth || layout.offsetY + height > layout.canvasHeight) {
            throw ImageCompileError(Error::Dimensions, "Requested frame exceeds its canvas");
        }
        image = {layout.canvasWidth, layout.canvasHeight, {0},
                 {IndexedImageFrame{.offsetX = layout.offsetX, .offsetY = layout.offsetY}}};
    }
    if (!options.preservePalette) image.palette = {0};
    auto& frame = image.frames[options.frame];
    frame.width = width;
    frame.height = height;
    if (options.order && frame.order != *options.order) {
        frame.order = *options.order;
        result.layoutChanges.emplace_back("pixel_order");
    }
    frame.indices.resize(pixels);

    std::unordered_map<std::uint32_t, std::size_t> histogram;
    std::vector<std::uint32_t> colors;
    std::vector<std::uint32_t> normalized;
    constexpr std::uint32_t Transparent = 0x1000000;
    normalized.reserve(pixels);
    for (const auto pixel : source.pixels) {
        if (!options.alphaThreshold && pixel.alpha != 0 && pixel.alpha != 255) {
            throw ImageCompileError(Error::Alpha, "Native images cannot represent partial alpha");
        }
        const bool opaque = options.alphaThreshold ? pixel.alpha >= *options.alphaThreshold : pixel.alpha != 0;
        result.transparencyChanges += pixel.alpha != (opaque ? 255 : 0);
        const auto value = rgb(pixel);
        if (!opaque) {
            if (value && options.transparentRgb == TransparentRgbPolicy::Reject && pixel.alpha == 0) {
                throw ImageCompileError(Error::TransparentRgb, "Native transparent pixels cannot retain hidden RGB");
            }
            if (value && pixel.alpha == 0) ++result.transparencyChanges;
            normalized.push_back(Transparent);
            continue;
        }
        const auto [color, inserted] = histogram.try_emplace(value, 0);
        ++color->second;
        if (inserted) colors.push_back(value);
        normalized.push_back(value);
    }

    result.originalColours = histogram.size();
    std::unordered_map<std::uint32_t, std::uint8_t> indices;
    for (std::size_t i = 1; i < image.palette.size(); ++i) indices.try_emplace(image.palette[i], i);
    std::array<bool, MaxIndexedImagePaletteSize> required{};
    for (std::size_t i = 0; i < image.frames.size(); ++i) {
        if (i == options.frame) continue;
        for (auto index : image.frames[i].indices) required[index] = true;
    }
    std::vector<std::size_t> available;
    for (std::size_t i = 1; i < image.palette.size(); ++i) {
        if (!required[i] && !histogram.contains(image.palette[i])) available.push_back(i);
    }
    auto free = available.begin();
    if (options.palette == PalettePolicy::Quantize) {
        std::ranges::stable_sort(colors, [&](auto a, auto b) { return histogram.at(a) > histogram.at(b); });
    }
    for (auto color : colors) {
        if (indices.contains(color)) continue;
        if (image.palette.size() < MaxIndexedImagePaletteSize) {
            indices.emplace(color, image.palette.size());
            image.palette.push_back(color);
        } else if (free != available.end()) {
            const auto slot = *free++;
            indices.erase(image.palette[slot]);
            image.palette[slot] = color;
            indices.emplace(color, slot);
        } else if (options.palette == PalettePolicy::Exact) {
            throw ImageCompileError(Error::Palette, "Image exceeds the native palette capacity of 254 opaque colors");
        }
    }
    for (auto color : colors) {
        if (indices.contains(color)) continue;
        const auto closest = std::ranges::min_element(image.palette.begin() + 1, image.palette.end(),
            [&](auto a, auto b) { return distance(a, color) < distance(b, color); });
        indices.emplace(color, closest - image.palette.begin());
        const double error = std::sqrt(distance(*closest, color));
        result.quantized = true;
        result.maxColourError = std::max(result.maxColourError, error);
        result.meanColourError += error * histogram.at(color);
    }
    std::unordered_set<std::uint8_t> used;
    std::size_t opaqueCount = 0;
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const auto color = normalized[y * width + x];
            std::uint8_t index = color == Transparent ? 0 : indices.at(color);
            if (index && options.preservePalette && previous && x < previous->width && y < previous->height) {
                const auto originalIndex = previous->indices[address(*previous, x, y)];
                if (originalIndex && image.palette[originalIndex] == color) index = originalIndex;
            }
            frame.indices[address(frame, x, y)] = index;
            if (index) {
                ++opaqueCount;
                used.insert(index);
            }
        }
    }
    if (previous) {
        for (std::size_t y = 0; y < previous->height; ++y) {
            for (std::size_t x = 0; x < previous->width; ++x) {
                const bool wasOpaque = previous->indices[address(*previous, x, y)] != 0;
                const bool isOpaque = x < frame.width && y < frame.height &&
                    frame.indices[address(frame, x, y)] != 0;
                result.changedTransparencyFromOriginal += wasOpaque != isOpaque;
            }
        }
        for (std::size_t y = 0; y < frame.height; ++y) {
            const auto start = y < previous->height ? previous->width : 0;
            for (std::size_t x = start; x < frame.width; ++x) {
                result.changedTransparencyFromOriginal += frame.indices[address(frame, x, y)] != 0;
            }
        }
    }
    std::unordered_set<std::uint32_t> resulting;
    for (auto index : used) resulting.insert(image.palette[index]);
    result.resultingColours = resulting.size();
    if (opaqueCount) result.meanColourError /= opaqueCount;
    if (result.quantized) result.warnings.emplace_back("RGB colours quantized");
    if (result.transparencyChanges) result.warnings.emplace_back("Transparency normalized");
    IndexedImageEncoder{}.encode(image);
    return result;
}

}
