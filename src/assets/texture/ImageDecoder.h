#pragma once

#include <cstdint>
#include <span>

#include "texture/NativeImage.h"

namespace eld::texture {

class ImageDecoder {
public:
    NativeImage decode(std::span<const std::uint8_t> data,
                       std::span<const std::uint8_t> index) const;
};

}
