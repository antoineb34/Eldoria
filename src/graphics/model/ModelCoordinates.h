#pragma once

#include <cmath>

#include "math/Vec2.h"
#include "math/Vec3.h"
#include "assets/model/Model.h"

namespace eld::graphics {

inline eld::math::Vec3 toGraphicsPosition(
    const eld::assets::model::Vertex& vertex
) {
    return {
        vertex.x,
        -vertex.y,
        vertex.z
    };
}

inline eld::math::Vec2 projectUv(
    const eld::math::Vec3& point,
    const eld::math::Vec3& origin,
    const eld::math::Vec3& uPoint,
    const eld::math::Vec3& vPoint
) {
    const eld::math::Vec3 uAxis = uPoint - origin;
    const eld::math::Vec3 vAxis = vPoint - origin;
    const eld::math::Vec3 relative = point - origin;

    const float uu = uAxis.dot(uAxis);
    const float uv = uAxis.dot(vAxis);
    const float vv = vAxis.dot(vAxis);

    const float relativeU = relative.dot(uAxis);
    const float relativeV = relative.dot(vAxis);

    const float denominator = uu * vv - uv * uv;

    if (std::abs(denominator) <= 0.000001f) {
        return {};
    }

    return {
        (vv * relativeU - uv * relativeV) /
            denominator,
        (uu * relativeV - uv * relativeU) /
            denominator
    };
}

}
