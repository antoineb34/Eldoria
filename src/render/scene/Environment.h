#pragma once

#include "math/Vec3.h"

namespace eld::render {

// Lighting and effects in scene space. A scene without an environment keeps
// the renderer's base lighting and material sampling.
struct Environment {
    eld::math::Vec3 ambientLight{1.0f, 1.0f, 1.0f};
    eld::math::Vec3 sunlightColor{};

    // Unit vector pointing from the scene toward the light.
    eld::math::Vec3 sunlightDirection{0.0f, 1.0f, 0.0f};

    eld::math::Vec3 fogColor{};
    bool shadows = false;

    // Enable mipmaps for compatible nearest-filtered opaque materials.
    bool pixelMipmaps = false;
    float waterTimeSeconds = 0.0f;
};

}
