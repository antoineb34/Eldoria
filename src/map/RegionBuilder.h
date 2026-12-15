#pragma once

#include <cstdint>
#include <functional>
#include <utility>

#include "location/LocationLoader.h"
#include "region/RegionStore.h"
#include "world/Region.h"

namespace eld::runtime::map {

using SpawnSource = std::function<const std::vector<eld::region::RegionData::Location>&(std::uint16_t)>;
using TerrainSource = std::function<const eld::region::RegionData&(std::uint16_t)>;

// Width east and length north in tiles for the supplied native turn.
std::pair<int, int> locationFootprint(const eld::region::RegionData::Location& spawn,
                                      const std::optional<eld::location::LocationData>& definition);

class RegionBuilder {
public:
    eld::world::Region build(
        std::uint16_t regionId,
        const eld::region::RegionStore& maps,
        const eld::location::LocationLoader& locations,
        const SpawnSource& source = {},
        const eld::world::Terrain* existingTerrain = nullptr,
        const TerrainSource& terrainSource = {}
    ) const;

    eld::world::Location preview(
        std::uint16_t regionId, const eld::region::RegionData::Location& spawn,
        const std::vector<eld::region::RegionData::Location>& otherSpawns, const eld::region::RegionStore& maps,
        const eld::location::LocationLoader& definitions, const eld::world::Terrain& terrain
    ) const;
};

}
