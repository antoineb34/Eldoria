#include "TextureBuilder.h"

#include <utility>

namespace eld::graphics {

std::shared_ptr<const eld::render::Texture> TextureBuilder::build(const eld::image::ImageData& image) const {
    std::vector<std::uint8_t> rgba;
    rgba.reserve(image.pixels.size() * 4);
    for (const auto& pixel : image.pixels) {
        rgba.push_back(pixel.red);
        rgba.push_back(pixel.green);
        rgba.push_back(pixel.blue);
        rgba.push_back(pixel.alpha);
    }
    return eld::render::Texture::create(image.width, image.height, std::move(rgba));
}

}
