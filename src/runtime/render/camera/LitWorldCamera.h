#pragma once

#include <cmath>

#include "Camera.h"

namespace eld::render::opengl {

struct LitWorldCamera {
    eld::math::Vec3 right;
    eld::math::Vec3 up;
    eld::math::Vec3 forward;
    float horizontalProjectionScale;
    float verticalProjectionScale;
};

inline LitWorldCamera buildLitWorldCamera(const Camera& camera)
{
    // The LitWorld view looks along -Z at zero yaw and pitch.
    const float yawCos = std::cos(camera.rotation.y);
    const float yawSin = std::sin(camera.rotation.y);
    const float pitchCos = std::cos(camera.rotation.x);
    const float pitchSin = std::sin(camera.rotation.x);
    const float aspect = static_cast<float>(camera.viewportWidth) / camera.viewportHeight;
    const float projectionScale = 1.0f / std::tan(camera.verticalFov * 0.5f);

    return {
        {yawCos, 0.0f, -yawSin},
        {yawSin * pitchSin, pitchCos, yawCos * pitchSin},
        {-yawSin * pitchCos, pitchSin, -yawCos * pitchCos},
        projectionScale / aspect,
        projectionScale,
    };
}

}
