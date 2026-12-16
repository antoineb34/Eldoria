#pragma once

#include <cstddef>

#include "definition/floor/FloorStore.h"
#include "math/Vec4.h"
#include "world/region/Region.h"

namespace eld::graphics::terrain
{

struct TerrainCornerShades
{
    int southwest = 0;
    int southeast = 0;
    int northeast = 0;
    int northwest = 0;
};

struct TerrainSurfaceLighting
{
    TerrainCornerShades shades{};
    bool visible = false;
};

struct TerrainTileLighting
{
    TerrainSurfaceLighting underlay{};
    TerrainSurfaceLighting overlay{};
};

TerrainTileLighting buildTerrainLighting(
    const eld::world::Region& terrain,
    const eld::world::TerrainLayerPosition& position,
    const eld::floor::FloorStore& floors
);

int classicShadeForPoint(
    int pointType,
    const TerrainCornerShades& shades
);

eld::math::Vec4 classicTerrainColor(
    int shade,
    bool textured
);

}
