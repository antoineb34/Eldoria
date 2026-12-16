#pragma once

#include <span>
#include <string>
#include "image/RgbaImage.h"
#include "image/ImageDifference.h"

namespace eld::forge {

enum class PreviewKind { Original, Modified, SideBySide, Difference, Enlarged, Palette, Tiled, Sheet };

struct PreviewOptions {
    PreviewKind kind = PreviewKind::Modified;
    std::uint16_t scale = 4;
    bool grid = false;
    std::uint16_t tileColumns = 3;
    std::uint16_t tileRows = 3;
};

struct ImagePreview {
    graphics::RgbaImage pixels;
    std::string metadata;
};

ImageDifference compareImages(const graphics::RgbaImage& original, const graphics::RgbaImage& draft);
ImagePreview previewImage(const graphics::RgbaImage& original, const graphics::RgbaImage& draft,
                          const PreviewOptions& options, std::span<const std::uint32_t> palette = {},
                          std::span<const graphics::RgbaImage> frames = {});

}
