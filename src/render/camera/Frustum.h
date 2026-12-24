#pragma once

#include <cmath>
#include <limits>
#include "render/camera/CameraView.h"
#include "render/model/Mesh.h"
#include "math/Mat4.h"

namespace eld::render {

inline bool outsideCameraFrustum(const ModelBounds& bounds, const eld::math::Mat4& modelMatrix,
                          const Camera& camera, const CameraView& view)
{
    enum ClipPlane : unsigned { Left = 1, Right = 2, Bottom = 4, Top = 8, Near = 16, Far = 32 };
    unsigned sharedPlanes = Left | Right | Bottom | Top | Near | Far;
    const float clipRange = camera.farPlane - camera.nearPlane;
    const float depthScale = (camera.farPlane + camera.nearPlane) / clipRange;
    const float depthOffset = (2.0f * camera.farPlane * camera.nearPlane) / clipRange;
    for (float x : {bounds.minimum.x, bounds.maximum.x})
    {
        for (float y : {bounds.minimum.y, bounds.maximum.y})
        {
            for (float z : {bounds.minimum.z, bounds.maximum.z})
            {
                const auto point = modelMatrix.transformPoint({x, y, z});
                const auto offset = point - camera.position;
                const float horizontal = offset.dot(view.right) * view.horizontalProjectionScale;
                const float vertical = offset.dot(view.up) * view.verticalProjectionScale;
                const float depth = offset.dot(view.forward);
                const float clipDepth = depthScale * depth - depthOffset;
                if (!std::isfinite(horizontal) || !std::isfinite(vertical) || !std::isfinite(clipDepth))
                {
                    return false;
                }

                // Leave a margin for rounding differences between the CPU and the shader.
                const float margin = 0.0001f + 16.0f * std::numeric_limits<float>::epsilon() *
                    (std::abs(horizontal) + std::abs(vertical) + std::abs(depth) +
                     std::abs(point.x) + std::abs(point.y) + std::abs(point.z));
                const unsigned planes = (horizontal < -depth - margin ? Left : 0u) |
                    (horizontal > depth + margin ? Right : 0u) |
                    (vertical < -depth - margin ? Bottom : 0u) |
                    (vertical > depth + margin ? Top : 0u) |
                    (clipDepth < -depth - margin ? Near : 0u) |
                    (clipDepth > depth + margin ? Far : 0u);
                sharedPlanes &= planes;
                if (sharedPlanes == 0)
                {
                    return false;
                }
            }
        }
    }
    return true;
}

}
