#pragma once

#include <cstdint>
#include <functional>
#include <span>
#include <vector>

#include "definition/location/LocationStore.h"
#include "region/RegionStore.h"
#include "world/region/Region.h"

namespace eld::world {

// Authoring can supply unsaved placements and neighbor terrain during a rebuild.
using SpawnSource = std::function<const std::vector<eld::region::RegionData::Location>&(std::uint16_t)>;
using TerrainSource = std::function<const eld::region::RegionData&(std::uint16_t)>;

class RegionLoader {
public:
    RegionLoader(const eld::region::RegionStore& regions, const eld::location::LocationStore& definitions)
        : regions_(regions), definitions_(definitions) {}

    Region load(const eld::region::RegionData& data, const SpawnSource& spawns = {},
                const TerrainSource& neighborTerrain = {}) const;

    Location preview(const eld::region::RegionData::Location& spawn,
                     std::span<const eld::region::RegionData::Location> otherSpawns,
                     const Region& region) const;

private:
    const eld::region::RegionStore& regions_;
    const eld::location::LocationStore& definitions_;
};

}
