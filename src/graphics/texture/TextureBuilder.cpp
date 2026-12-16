#include "TextureBuilder.h"

namespace eld::graphics {

std::shared_ptr<const render::Texture> TextureBuilder::build(const RgbaImage& image) const {
    const auto bytes = image.bytes();
    return render::Texture::create(image.width, image.height, {bytes.begin(), bytes.end()});
}

}
