#pragma once

#include <filesystem>
#include "image/RgbaImage.h"

namespace eld::graphics {

class PngWriter {
public:
    std::vector<std::uint8_t> encode(const RgbaImage& image) const;
    void write(const std::filesystem::path& path, const RgbaImage& image) const;
};

}
