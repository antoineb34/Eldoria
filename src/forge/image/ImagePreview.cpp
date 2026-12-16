#include "image/ImagePreview.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <nlohmann/json.hpp>

#include "image/ImageOperation.h"
#include "session/Validation.h"

namespace eld::forge {
namespace {

using graphics::Rgba;
using graphics::RgbaImage;

const Rgba* pixel(const RgbaImage& image, std::size_t x, std::size_t y) {
    return x < image.width && y < image.height ? &image.pixels[y * image.width + x] : nullptr;
}

bool changed(const RgbaImage& first, const RgbaImage& second, std::size_t x, std::size_t y) {
    const auto* a = pixel(first, x, y);
    const auto* b = pixel(second, x, y);
    return a && b ? *a != *b : a || b;
}

void paste(RgbaImage& target, const RgbaImage& source, std::size_t x, std::size_t y) {
    for (std::size_t row = 0; row < source.height; ++row) {
        std::copy_n(source.pixels.begin() + row * source.width, source.width,
                    target.pixels.begin() + (row + y) * target.width + x);
    }
}

void digits(RgbaImage& image, std::uint32_t value, std::size_t x, std::size_t y) {
    constexpr std::array digit{
        "111101101101111", "010110010010111", "111001111100111", "111001111001111", "101101111001001",
        "111100111001111", "111100111101111", "111001001001001", "111101111101111", "111101111001111"
    };
    for (auto c : std::to_string(value)) {
        const std::string_view pattern = digit[c - '0'];
        for (std::size_t i = 0; i < pattern.size(); ++i) {
            if (pattern[i] == '1') image.pixels[(y + i / 3) * image.width + x + i % 3] = {255,255,255,255};
        }
        x += 4;
    }
}

}

ImageDifference compareImages(const RgbaImage& original, const RgbaImage& draft) {
    const auto width = std::max(original.width, draft.width), height = std::max(original.height, draft.height);
    ImageDifference result{.dimensionsChanged = original.width != draft.width || original.height != draft.height};
    Point low{width, height}, high{0, 0};
    const auto mark = [&](std::uint32_t x, std::uint32_t y) {
        ++result.pixels;
        low = {std::min(low.x, x), std::min(low.y, y)};
        high = {std::max(high.x, x), std::max(high.y, y)};
    };
    for (std::uint32_t y = 0; y < original.height; ++y) {
        for (std::uint32_t x = 0; x < original.width; ++x) {
            if (changed(original, draft, x, y)) mark(x, y);
        }
    }
    for (std::uint32_t y = 0; y < draft.height; ++y) {
        const auto start = y < original.height ? original.width : 0;
        for (std::uint32_t x = start; x < draft.width; ++x) mark(x, y);
    }
    if (result.pixels) result.bounds = Rectangle{low, high.x - low.x + 1, high.y - low.y + 1};
    return result;
}

ImagePreview previewImage(const RgbaImage& original, const RgbaImage& draft, const PreviewOptions& options,
                          std::span<const std::uint32_t> palette, std::span<const RgbaImage> frames) {
    RgbaImage image;
    std::string_view kind;
    switch (options.kind) {
    case PreviewKind::Original: image = original; kind = "original"; break;
    case PreviewKind::Modified: image = draft; kind = "modified"; break;
    case PreviewKind::SideBySide:
        kind = "side_by_side";
        image = blankImage(original.width + 1 + draft.width, std::max(original.height, draft.height));
        paste(image, original, 0, 0);
        paste(image, draft, original.width + 1, 0);
        break;
    case PreviewKind::Difference:
        kind = "difference";
        image = blankImage(std::max(original.width, draft.width), std::max(original.height, draft.height));
        for (std::uint32_t y = 0; y < image.height; ++y) {
            for (std::uint32_t x = 0; x < image.width; ++x) {
                if (changed(original, draft, x, y)) image.pixels[y * image.width + x] = {255, 26, 128, 255};
                else if (const auto* p = pixel(draft, x, y)) image.pixels[y * image.width + x] = {p->red,p->green,p->blue,static_cast<std::uint8_t>(p->alpha / 3)};
            }
        }
        break;
    case PreviewKind::Enlarged:
        kind = "enlarged";
        if (!options.scale || options.scale > 32) throw ForgeError(ErrorKind::Operation, "Preview scale must be between 1 and 32");
        image = blankImage(draft.width * options.scale, draft.height * options.scale);
        for (std::uint32_t y = 0; y < image.height; ++y) {
            for (std::uint32_t x = 0; x < image.width; ++x) {
                auto& p = image.pixels[y * image.width + x];
                p = draft.pixels[(y / options.scale) * draft.width + x / options.scale];
                if (options.grid && options.scale > 2 && (x % options.scale == 0 || y % options.scale == 0)) p = {90,90,90,255};
            }
        }
        break;
    case PreviewKind::Tiled:
        kind = "tiled";
        if (!options.tileColumns || !options.tileRows || options.tileColumns > 16 || options.tileRows > 16)
            throw ForgeError(ErrorKind::Operation, "Preview tile counts must be between 1 and 16");
        image = blankImage(draft.width * options.tileColumns, draft.height * options.tileRows);
        for (std::size_t y = 0; y < options.tileRows; ++y) {
            for (std::size_t x = 0; x < options.tileColumns; ++x) paste(image, draft, x * draft.width, y * draft.height);
        }
        break;
    case PreviewKind::Palette:
        kind = "palette";
        if (palette.empty()) throw ForgeError(ErrorKind::Operation, "No indexed palette is available for preview");
        image = blankImage(16 * 18, ((palette.size() + 15) / 16) * 16, {28,28,28,255});
        for (std::size_t index = 0; index < palette.size(); ++index) {
            const auto x = (index % 16) * 18, y = (index / 16) * 16;
            const auto color = palette[index];
            const Rgba p{static_cast<std::uint8_t>(color >> 16), static_cast<std::uint8_t>(color >> 8),
                         static_cast<std::uint8_t>(color), static_cast<std::uint8_t>(index ? 255 : 0)};
            for (std::size_t row = 0; row < 8; ++row) std::fill_n(image.pixels.begin() + (y + row) * image.width + x, 17, p);
            digits(image, index, x + 1, y + 9);
        }
        break;
    case PreviewKind::Sheet: {
        kind = "sheet";
        if (frames.empty()) throw ForgeError(ErrorKind::Operation, "No frames are available for sheet preview");
        std::uint32_t width = 0, height = 0;
        for (const auto& frame : frames) { width = std::max(width, frame.width); height = std::max(height, frame.height); }
        constexpr std::uint32_t Columns = 4;
        image = blankImage((width + 1) * std::min<std::size_t>(Columns, frames.size()),
                           (height + 1) * ((frames.size() + Columns - 1) / Columns));
        for (std::size_t i = 0; i < frames.size(); ++i) paste(image, frames[i], (i % Columns) * (width + 1), (i / Columns) * (height + 1));
        break;
    }
    }
    const auto diff = compareImages(original, draft);
    nlohmann::json metadata{
        {"type", kind}, {"width", image.width}, {"height", image.height}, {"changed_pixels", diff.pixels},
        {"dimensions_changed", diff.dimensionsChanged}, {"frame_count", frames.size()},
        {"tile_columns", options.tileColumns}, {"tile_rows", options.tileRows}, {"scale", options.scale}, {"grid", options.grid}
    };
    if (options.kind == PreviewKind::Palette) metadata["palette_rgb24"] = palette;
    return {std::move(image), metadata.dump(2) + "\n"};
}

}
