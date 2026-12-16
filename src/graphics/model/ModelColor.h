#pragma once

#include <algorithm>
#include <cstdint>

#include "math/Vec3.h"
#include "math/Vec4.h"

namespace eld::graphics {

inline math::Vec3 unpackHsl(std::uint16_t color) {
    return {
        static_cast<float>((color >> 10) & 0x3f) / 64.0f,
        static_cast<float>((color >> 7) & 0x07) / 7.0f,
        static_cast<float>(color & 0x7f) / 127.0f
    };
}

inline math::Vec3 hslToRgb(math::Vec3 hsl) {
    const auto hueToRgb = [](float p, float q, float t) {
        if (t < 0) {
            t += 1;
        }
        if (t > 1) {
            t -= 1;
        }
        if (t < 1.0f / 6.0f) {
            return p + (q - p) * 6.0f * t;
        }
        if (t < 1.0f / 2.0f) {
            return q;
        }
        if (t < 2.0f / 3.0f) {
            return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
        }
        return p;
    };
    const auto [h, s, l] = hsl;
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
        std::clamp(blue, 0.0f, 1.0f)
    };
}

inline math::Vec4 renderColor(std::uint16_t color, std::uint8_t alpha) {
    const auto rgb = hslToRgb(unpackHsl(color));
    return {rgb.x, rgb.y, rgb.z, 1.0f - static_cast<float>(alpha) / 255.0f};
}

}
