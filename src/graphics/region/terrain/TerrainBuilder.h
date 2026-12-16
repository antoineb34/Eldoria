#pragma once

#include <cstddef>
#include <vector>

#include "definition/floor/FloorStore.h"
#include "render/model/RenderModel.h"
#include "texture/TextureLibrary.h"
#include "world/region/Region.h"

namespace eld::graphics {

class TerrainBuilder {
public:
    // scenePlane is the effective World/scene plane.
    //
    // The builder internally selects every source terrain
    // layer that projects onto it.
    eld::render::RenderModel build(
        const eld::world::Region& terrain,
        std::size_t scenePlane,
        const eld::floor::FloorStore& floors,
        TextureLibrary& textures,
        std::vector<int>* meshSourcePlanes = nullptr
    ) const;
};

}
