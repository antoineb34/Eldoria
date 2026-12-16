#pragma once

#include "image/ImageSelection.h"

namespace eld::forge {

struct Difference {
    std::size_t pixels = 0;
    bool dimensionsChanged = false;
    std::optional<Rectangle> bounds;
};

}
