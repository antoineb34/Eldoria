#pragma once

#include <cstdint>

#include "definition/floor/FloorStore.h"
#include "definition/location/LocationStore.h"
#include "region/RegionStore.h"
#include "region/RegionBuilder.h"
#include "world/region/RegionLoader.h"
#include "model/ModelStore.h"
#include "model/ModelLibrary.h"
#include "texture/TextureLibrary.h"
#include "views/map/MapViewState.h"

namespace eld::elforge {

class MapView {
public:
  MapView(const eld::assets::region::RegionStore &regions,
          const eld::floor::FloorStore &floors,
          const eld::location::LocationStore &locations,
          const eld::assets::model::ModelStore &models,
          eld::graphics::ModelLibrary &modelLibrary,
          eld::graphics::TextureLibrary &textureLibrary);

  MapViewState build(const eld::assets::metadata::RegionIndexEntry &indexEntry) const;
  MapViewState build(const eld::assets::metadata::RegionIndexEntry &indexEntry,
                     const eld::assets::region::Region& source, eld::world::Region region) const;

private:
  const eld::assets::region::RegionStore &regions_;
  eld::world::RegionLoader regionLoader_;
  eld::graphics::RegionBuilder regionBuilder_;
};

} // namespace eld::elforge
