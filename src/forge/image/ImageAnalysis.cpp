#include "image/ImageAnalysis.h"

namespace eld::forge {

ImageAnalysis analyzeImage(const graphics::RgbaImage& image, const ImageSelections& selections,
                           const assets::image::IndexedImage* indexed) {
    ImageAnalysis result{.width = image.width, .height = image.height};
    for (const auto p : image.pixels) {
        result.transparent += p.alpha == 0;
        result.translucent += p.alpha > 0 && p.alpha < 255;
        ++result.histogram[std::uint32_t{p.red} << 24 | std::uint32_t{p.green} << 16 |
                           std::uint32_t{p.blue} << 8 | p.alpha];
    }
    for (const auto& [name, selection] : selections) {
        result.selections.emplace(name, std::pair{selection.count, selection.bounds});
    }
    if (indexed) {
        result.canvasWidth = indexed->canvasWidth;
        result.canvasHeight = indexed->canvasHeight;
        result.transparentIndex = indexed->transparentIndex;
        result.palette = indexed->palette;
        result.frames = indexed->frames;
        for (auto& frame : result.frames) frame.indices.clear();
    }
    return result;
}

}
