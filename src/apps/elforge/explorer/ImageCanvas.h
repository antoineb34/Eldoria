#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <nlohmann/json_fwd.hpp>

#include "image/ImageOperation.h"

namespace eld::elforge {

struct ImageCanvas {
    enum Tool { Pencil, Eraser, Bucket, Pick, Box, Wand };
    int tool=Pencil, radius=0, tolerance=0;
    std::array<float,4> fill{1.f,1.f,1.f,1.f};
    std::string mask="all";
    bool showMask=true, grid=false, bilinear=false;
    float zoom=0.f, panX=0.f, panY=0.f;
    int textureZoom=-1;
    std::array<int,4> rectangle{0,0,1,1};
    std::array<int,2> dimensions{0,0};
    float brightness=0;
    int frameChoice=0;

    bool quantize=false, discardHidden=false, thresholdAlpha=false;
    bool growCanvas=false, rebuildPalette=false;
    int threshold=128;
    nlohmann::json options() const;
    graphics::Rgba colour() const;
    void pick(graphics::Rgba pixel);
    struct ConversionPreview {
        std::uint64_t revision=UINT64_MAX;
        std::size_t original=0, resulting=0, transparency=0;
        bool quantized=false;
        double maxError=0;
        std::vector<std::uint32_t> palette;
        std::vector<std::string> warnings;
        std::string error;
    } conversion;
};

// Only the visible document can have a stroke in progress. Its uncommitted
// pixels never enter a session, undo history or export.
struct PixelGesture {
    std::string key, draft;
    std::uint64_t revision, previewRevision;
    int lastFrame=0, tool=0;
    std::uint8_t radius=0;
    graphics::Rgba colour;
    std::string mask;
    std::vector<forge::Point> points;
    forge::ImageSelections selections;
    std::shared_ptr<graphics::RgbaImage> pixels;
    forge::ImageOperation operation(std::vector<forge::Point> path) const;
    void append(forge::Point point);
};

} // namespace eld::elforge
