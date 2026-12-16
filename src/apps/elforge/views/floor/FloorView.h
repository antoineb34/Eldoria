#pragma once

#include "definition/floor/FloorDefinition.h"
#include "image/RgbaImage.h"

namespace eld::elforge {

class FloorView {
public:
  eld::graphics::RgbaImage build(const eld::floor::FloorDefinition &floor) const;
};

} // namespace eld::elforge
