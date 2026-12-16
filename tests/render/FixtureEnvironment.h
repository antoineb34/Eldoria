#pragma once

#include "render/scene/Environment.h"

namespace eld::test {

// Lighting inputs used by the inherited lit-world renderer fixtures.
inline const render::Environment FixtureEnvironment{
    .ambientLight = {0.69f, 0.73f, 0.77f},
    .sunlightColor = {0.43f, 0.37f, 0.30f},
    .sunlightDirection = math::Vec3{-0.52f, 0.84f, 0.33f}.normalized(),
    .fogColor = {0.31f, 0.40f, 0.455f},
    .shadows = true,
    .pixelMipmaps = true,
};

}
