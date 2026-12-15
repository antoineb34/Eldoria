#pragma once

#include "font/BitmapFont.h"
#include "image/RgbaImage.h"

namespace eld::elforge {

class FontView {
public:
  eld::graphics::RgbaImage build(const eld::font::BitmapFont &font) const;
};

} // namespace eld::elforge
