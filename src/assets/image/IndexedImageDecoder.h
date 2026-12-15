#pragma once

#include <cstdint>
#include <span>

#include "image/IndexedImage.h"

namespace eld::assets::image {

class IndexedImageDecoder {
public:
    IndexedImage decode(std::span<const std::uint8_t> data,
                       std::span<const std::uint8_t> index) const;
};

}
