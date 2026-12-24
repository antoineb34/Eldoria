#pragma once

#include <cstddef>

#include "render/scene/Object.h"

namespace eld::graphics {

struct PlacedLocation {
    std::size_t locationIndex; // Index in the owning region's decoded locations.
    eld::render::Object object;
};

}
