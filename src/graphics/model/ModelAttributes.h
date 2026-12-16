#pragma once

#include "assets/model/Model.h"
#include "math/Vec2.h"
#include "math/Vec3.h"
#include "math/Vec4.h"

namespace eld::graphics {

math::Vec3 toGraphicsPosition(const assets::model::Vertex& vertex);
math::Vec4 expandNativeColor(std::uint16_t color, std::uint8_t alpha);
math::Vec2 projectUv(const math::Vec3& point, const math::Vec3& origin,
                     const math::Vec3& uPoint, const math::Vec3& vPoint);

}
