#pragma once

#include <optional>
#include "world/region/Region.h"

namespace eld::forge {

// Painting addresses a source layer. Movement uses the loaded tile's
// projected scene plane, which can differ on a bridge.
inline std::optional<world::TilePosition> playtestSpawn(
        const world::Region& region, world::TerrainLayerPosition selected) {
    if (!region.contains(selected)) return std::nullopt;
    return world::TilePosition{selected.x, selected.y, region.tile(selected).scenePlane};
}

}
