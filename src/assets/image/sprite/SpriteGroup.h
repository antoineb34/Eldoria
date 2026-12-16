#pragma once

#include "image/IndexedImage.h"

namespace eld::assets::image {

struct SpriteGroup {
    // A group has one shared canvas and palette. Frame IDs are the ordered
    // positions in the record. The Store resolves the archive member.
    IndexedImage indexed;

    bool operator==(const SpriteGroup&) const = default;
};

}
