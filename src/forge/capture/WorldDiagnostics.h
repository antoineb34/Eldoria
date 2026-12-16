#pragma once

#include "graphics/image/RgbaImage.h"
#include "world/World.h"

namespace eld::forge {

struct WorldDiagnostics {
    graphics::RgbaImage elevation;
    graphics::RgbaImage surfaces;
    graphics::RgbaImage collision;
    graphics::RgbaImage footprints;
    float minElevation;
    float maxElevation;
};

// North is at the top. Each authoritative tile is shown as 4x4 pixels.
WorldDiagnostics worldDiagnostics(const world::World& world, std::uint16_t region,
                                  int sourcePlane, int movementPlane);

}
