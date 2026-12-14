#pragma once

#include <cstdint>
#include <functional>

#include "location/LocationLoader.h"
#include "map/MapLoader.h"
#include "world/Region.h"

namespace eld::runtime::map {

using SpawnSource = std::function<const eld::map::MapLocationData&(std::uint16_t)>;

class RegionBuilder {
public:
    eld::world::Region build(
        std::uint16_t regionId,
        const eld::map::MapLoader& maps,
        const eld::location::LocationLoader& locations,
        const SpawnSource& source = {},
        const eld::world::Terrain* existingTerrain = nullptr
    ) const;

    eld::world::Location preview(
        std::uint16_t regionId, const eld::map::MapLocationSpawn& spawn,
        const eld::map::MapLocationData& otherSpawns, const eld::map::MapLoader& maps,
        const eld::location::LocationLoader& definitions, const eld::world::Terrain& terrain
    ) const;
};

}
