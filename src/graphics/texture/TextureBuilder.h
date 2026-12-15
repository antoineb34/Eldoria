#pragma once

#include "texture/NativeImage.h"
#include "render/texture/Texture.h"

namespace eld::graphics {

class TextureBuilder {
public:
    std::shared_ptr<const render::Texture> build(const texture::NativeImage& image,
                                                  std::uint16_t frameId = 0) const;
};

}
