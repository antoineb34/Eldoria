#pragma once

#include <map>
#include <string>
#include "image/ImageOperation.h"
#include "image/IndexedImage.h"

namespace eld::forge {

struct ImageAnalysis {
    std::uint32_t width, height;
    std::size_t transparent = 0;
    std::size_t translucent = 0;
    std::map<std::uint32_t, std::size_t> histogram;
    std::map<std::string, std::pair<std::size_t, std::optional<Rectangle>>> selections;
    std::optional<std::uint16_t> canvasWidth, canvasHeight;
    std::optional<std::uint8_t> transparentIndex;
    std::vector<std::uint32_t> palette;
    std::vector<assets::image::IndexedImageFrame> frames;
    std::optional<std::vector<std::uint16_t>> floorReferences;
};

ImageAnalysis analyzeImage(const graphics::RgbaImage& image, const ImageSelections& selections,
                           const assets::image::IndexedImage* indexed);

}
