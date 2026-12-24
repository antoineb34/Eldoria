#pragma once

#include <cmath>
#include <limits>
#include "math/Mat4.h"
#include "render/camera/Camera.h"
#include "render/model/Mesh.h"

namespace eld::render::shadows {

inline constexpr int ShadowSize = 1024;
inline constexpr float ShadowRadius = 34.0f;
inline constexpr float ShadowDepth = 72.0f;

inline bool outsideLightVolume(const ModelBounds& bounds, const eld::math::Mat4& lightTransform) {
    const auto halfSize = (bounds.maximum - bounds.minimum) * 0.5f;
    const auto center = lightTransform.transformPoint(bounds.minimum + halfSize);

    // The shadow projection is orthographic. Project the box's half extents
    // onto each light axis and compare its interval to the clip cube.
    const auto outsideAxis = [&](std::size_t axis, float coordinate) {
        const auto& matrix = lightTransform.m;
        const float radius = std::abs(matrix[0][axis]) * halfSize.x +
            std::abs(matrix[1][axis]) * halfSize.y + std::abs(matrix[2][axis]) * halfSize.z;
        const float magnitude = std::abs(coordinate);
        const float margin = 0.002f + 16.0f * std::numeric_limits<float>::epsilon() * (magnitude + radius);
        return std::isfinite(magnitude) && std::isfinite(radius) && magnitude - radius > 1.0f + margin;
    };
    return outsideAxis(0, center.x) || outsideAxis(1, center.y) || outsideAxis(2, center.z);
}

inline math::Mat4 lightViewProjection(const Camera& camera, const math::Vec3& sunlightDirection) {
    // Fit a bounded orthographic light view around the current camera's scene area.
    // Snap the light-space center to whole shadow texels as the camera moves.
    const auto referenceUp = sunlightDirection.x == 0.0f && sunlightDirection.z == 0.0f
        ? eld::math::Vec3{0.0f, 0.0f, 1.0f} : eld::math::Vec3{0.0f, 1.0f, 0.0f};
    const auto right = referenceUp.cross(sunlightDirection).normalized();
    const auto up = sunlightDirection.cross(right);
    const auto& cameraPosition = camera.position;
    constexpr float texel = 2.0f * ShadowRadius / ShadowSize;
    const float centerX = std::round(cameraPosition.dot(right) / texel) * texel;
    const float centerY = std::round(cameraPosition.dot(up) / texel) * texel;
    const float centerZ = cameraPosition.dot(sunlightDirection);
    return {{
        {right.x / ShadowRadius, up.x / ShadowRadius, -sunlightDirection.x / ShadowDepth, 0.0f},
        {right.y / ShadowRadius, up.y / ShadowRadius, -sunlightDirection.y / ShadowDepth, 0.0f},
        {right.z / ShadowRadius, up.z / ShadowRadius, -sunlightDirection.z / ShadowDepth, 0.0f},
        {-centerX / ShadowRadius, -centerY / ShadowRadius, centerZ / ShadowDepth, 1.0f}
    }};
}

}
