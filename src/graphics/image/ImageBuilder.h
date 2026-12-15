#pragma once

#include "image/IndexedImage.h"
#include "image/RgbaImage.h"

namespace eld::graphics {

class ImageBuilder {
public:
    RgbaImage build(const assets::image::IndexedImage& image, std::uint16_t frameId = 0) const;
};

}
