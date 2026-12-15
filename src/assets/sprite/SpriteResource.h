#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "texture/NativeImage.h"

namespace eld::sprite {

struct SpriteResource {
    std::string groupName;
    std::uint16_t frameId = 0;
    std::shared_ptr<const texture::NativeImage> image;
};

}
