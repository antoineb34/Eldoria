#pragma once

#include <cstdint>
#include <span>

#include "image/IndexedImage.h"
#include "binary/BinaryLayout.h"

namespace eld::assets::image {

class IndexedImageDecoder {
public:
    IndexedImage decode(std::span<const std::uint8_t> data,
                       std::span<const std::uint8_t> index,
                        binary::BinaryLayout* dataLayout=nullptr,
                        binary::BinaryLayout* indexLayout=nullptr) const;
};

}
