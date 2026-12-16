#include "model/ModelCoordinates.h"

#include <algorithm>
#include <cmath>

namespace eld::graphics {
namespace {

float hueToRgb(
    float p,
    float q,
    float t
) {
    if (t < 0.0f) {
        t += 1.0f;
    }

    if (t > 1.0f) {
        t -= 1.0f;
    }

    if (t < 1.0f / 6.0f) {
        return p + (q - p) * 6.0f * t;
    }

    if (t < 1.0f / 2.0f) {
        return q;
    }

    if (t < 2.0f / 3.0f) {
        return p + (q - p) *
            (2.0f / 3.0f - t) * 6.0f;
    }

    return p;
}

}

eld::math::Vec4 expandNativeColor(
    std::uint16_t color,
    std::uint8_t alpha
) {
    const float h =
        static_cast<float>((color >> 10) & 0x3F) /
        64.0f;

    const float s =
        static_cast<float>((color >> 7) & 0x07) /
        7.0f;

    const float l =
        static_cast<float>(color & 0x7F) /
        127.0f;

    float red = l;
    float green = l;
    float blue = l;

    if (s != 0.0f) {
        const float q =
            l < 0.5f
                ? l * (1.0f + s)
                : l + s - l * s;

        const float p = 2.0f * l - q;

        red = hueToRgb(p, q, h + 1.0f / 3.0f);
        green = hueToRgb(p, q, h);
        blue = hueToRgb(p, q, h - 1.0f / 3.0f);
    }

    return {
        std::clamp(red, 0.0f, 1.0f),
        std::clamp(green, 0.0f, 1.0f),
        std::clamp(blue, 0.0f, 1.0f),
        1.0f - static_cast<float>(alpha) / 255.0f
    };
}

eld::math::Vec3 toGraphicsPosition(
    const eld::assets::model::Vertex& vertex
) {
    return {
        vertex.x,
        -vertex.y,
        vertex.z
    };
}

eld::math::Vec2 projectUv(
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
