#pragma once

#include "image/RgbaImage.h"
#include "texture/NativeImage.h"

namespace eld::image {

enum class PalettePolicy {
    Exact
};

struct ImageCompileOptions {
    PalettePolicy palette = PalettePolicy::Exact;
};

class ImageCompiler {
public:
    texture::NativeImage compile(const RgbaImage& image, const ImageCompileOptions& options = {}) const;
};

}
