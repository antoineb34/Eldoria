#include "Texture.h"

#include <stdexcept>
#include <string>
#include <utility>

namespace eld::render {

Texture::Texture(std::uint32_t width, std::uint32_t height, std::vector<std::uint8_t> rgba)
    : width(width), height(height), rgba(std::move(rgba)) {}

std::shared_ptr<const Texture> Texture::create(std::uint32_t width, std::uint32_t height,
                                               std::vector<std::uint8_t> rgba) {
    const auto pixels = static_cast<std::uint64_t>(width) * height;
    if (pixels == 0 || rgba.size() % 4 != 0 || rgba.size() / 4 != pixels) {
        throw std::invalid_argument("Render texture " + std::to_string(width) + "x" +
            std::to_string(height) + " has " + std::to_string(rgba.size()) + " RGBA bytes");
    }
    return std::shared_ptr<const Texture>(new const Texture(width, height, std::move(rgba)));
}

}
