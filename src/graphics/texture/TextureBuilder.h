#pragma once

#include "image/ImageData.h"
#include "render/texture/Texture.h"

namespace eld::graphics {

class TextureBuilder {
public:
    std::shared_ptr<const eld::render::Texture> build(const eld::image::ImageData& image) const;
};

}
