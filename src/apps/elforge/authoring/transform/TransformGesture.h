#pragma once

#include <algorithm>
#include <cmath>

namespace eld::elforge::transformGesture {

// All factors are absolute relative to the drag-start revision. The same
// numerical input can be calculated by a headless authoring client.
inline float snap(float value, float step, bool enabled) {
    return enabled && step > 0.f ? std::round(value/step)*step : value;
}

inline float scaleFactor(float pixels, bool snapping = false) {
    if (!std::isfinite(pixels)) return 1.f;
    const float factor = std::exp(std::clamp(pixels*.012f,-4.6f,4.6f));
    return std::max(.01f,snap(factor,.1f,snapping));
}

inline float translation(float pixels, float unitsPerPixel, bool snapping) {
    if (!std::isfinite(pixels) || !std::isfinite(unitsPerPixel)) return 0.f;
    return snap(pixels*unitsPerPixel,8.f,snapping);
}

inline float rotation(float degrees, bool snapping) {
    return std::isfinite(degrees) ? snap(degrees,15.f,snapping) : 0.f;
}

}
