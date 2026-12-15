#pragma once

#include "floor/FloorData.h"
#include "image/RgbaImage.h"

namespace eld::elforge {

class FloorView {
public:
  eld::image::RgbaImage build(const eld::floor::FloorData &floor) const;
};

} // namespace eld::elforge
