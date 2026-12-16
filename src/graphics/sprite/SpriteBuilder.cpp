#include "sprite/SpriteBuilder.h"

#include "image/ImageBuilder.h"

namespace eld::graphics {

RgbaImage SpriteBuilder::build(const assets::image::SpriteGroup& group, std::uint16_t frameId) const {
    return ImageBuilder{}.build(group.indexed, ImageBounds::Canvas, frameId);
}

}
