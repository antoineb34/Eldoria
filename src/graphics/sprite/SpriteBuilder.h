#pragma once

#include "image/sprite/SpriteGroup.h"
#include "image/RgbaImage.h"

namespace eld::graphics {

class SpriteBuilder {
public:
    RgbaImage build(const assets::image::SpriteGroup& group, std::uint16_t frameId = 0) const;
};

}
