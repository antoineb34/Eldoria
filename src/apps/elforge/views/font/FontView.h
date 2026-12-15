#pragma once

#include "font/FontData.h"
#include "image/RgbaImage.h"

namespace eld::elforge {

class FontView {
public:
  eld::image::RgbaImage build(const eld::font::FontData &font) const;
};

} // namespace eld::elforge
