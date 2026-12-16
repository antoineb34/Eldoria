#pragma once

#include <memory>
#include <utility>

#include "definition/location/LocationDefinition.h"
#include "region/Region.h"
#include "world/location/Location.h"
#include "world/region/Terrain.h"

namespace eld::world {

class LocationLoader {
public:
    static std::pair<int, int> footprint(
        const eld::assets::region::Region::Location& spawn,
        const std::shared_ptr<const eld::location::LocationDefinition>& definition);

    Location load(const eld::assets::region::Region::Location& spawn,
                  const std::shared_ptr<const eld::location::LocationDefinition>& definition,
                  TerrainOrigin origin, int scenePlane, const Terrain& terrain, int displacement) const;

    // Neighboring locations can affect clipping without contributing geometry.
    Location loadClipping(const eld::assets::region::Region::Location& spawn,
                          const std::shared_ptr<const eld::location::LocationDefinition>& definition,
                          TerrainOrigin origin, int scenePlane) const;
};

}
