#pragma once

#include "image/RgbaImage.h"
#include "render/texture/Texture.h"

namespace eld::graphics {

class TextureBuilder {
public:
    std::shared_ptr<const render::Texture> build(const RgbaImage& image) const;
};

}
