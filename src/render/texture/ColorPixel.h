#pragma once

#include <cstdint>

namespace eld::render {

struct ColorPixel {
    std::uint8_t red = 0;
    std::uint8_t green = 0;
    std::uint8_t blue = 0;
    std::uint8_t alpha = 255;
};

}
