#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <vector>

#include "definition/location/LocationStore.h"
#include "region/RegionStore.h"
#include "world/region/Region.h"

namespace eld::world {

// Authoring can supply unsaved placements and neighbor terrain during a rebuild.
using SpawnSource = std::function<const std::vector<eld::assets::region::Region::Location>&(std::uint16_t)>;
using TerrainSource = std::function<std::shared_ptr<const assets::region::Region>(assets::region::RegionId)>;

class RegionLoader {
public:
    RegionLoader(const eld::assets::region::RegionStore& regions, const eld::location::LocationStore& definitions)
        : regions_(regions), definitions_(definitions) {}

    Region load(const eld::assets::region::Region& data, const SpawnSource& spawns = {},
                const TerrainSource& neighborTerrain = {}) const;

    Location preview(const eld::assets::region::Region::Location& spawn,
                     std::span<const eld::assets::region::Region::Location> otherSpawns,
                     const Region& region) const;

private:
    const eld::assets::region::RegionStore& regions_;
    const eld::location::LocationStore& definitions_;
};

}
