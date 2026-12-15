#pragma once

#include <cstdint>
#include <functional>
#include <utility>

#include "location/LocationLoader.h"
#include "map/MapLoader.h"
#include "world/Region.h"

namespace eld::runtime::map {

using SpawnSource = std::function<const eld::map::MapLocationData&(std::uint16_t)>;
using TerrainSource = std::function<const eld::map::TerrainData&(std::uint16_t)>;

// Width east and length north in tiles for the supplied native turn.
std::pair<int, int> locationFootprint(const eld::map::MapLocationSpawn& spawn,
                                      const std::optional<eld::location::LocationData>& definition);

class RegionBuilder {
public:
    eld::world::Region build(
        std::uint16_t regionId,
        const eld::map::MapLoader& maps,
        const eld::location::LocationLoader& locations,
        const SpawnSource& source = {},
        const eld::world::Terrain* existingTerrain = nullptr,
        const TerrainSource& terrainSource = {}
    ) const;

    eld::world::Location preview(
        std::uint16_t regionId, const eld::map::MapLocationSpawn& spawn,
        const eld::map::MapLocationData& otherSpawns, const eld::map::MapLoader& maps,
        const eld::location::LocationLoader& definitions, const eld::world::Terrain& terrain
    ) const;
};

}
