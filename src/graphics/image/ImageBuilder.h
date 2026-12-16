#pragma once

#include "image/IndexedImage.h"
#include "image/RgbaImage.h"

namespace eld::graphics {

enum class ImageBounds { Frame, Canvas };

class ImageBuilder {
public:
    RgbaImage build(const assets::image::IndexedImage& image, ImageBounds bounds, std::uint16_t frameId = 0) const;
};

}
