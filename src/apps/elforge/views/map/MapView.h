#pragma once

#include <cstdint>

#include "floor/FloorStore.h"
#include "location/LocationStore.h"
#include "region/RegionStore.h"
#include "model/ModelStore.h"
#include "model/ModelLibrary.h"
#include "texture/TextureSystem.h"
#include "views/map/MapViewState.h"

namespace eld::elforge {

class MapView {
public:
  MapView(const eld::region::RegionStore &loader,
          const eld::floor::FloorStore &floors,
          const eld::location::LocationStore &locations,
          eld::model::ModelStore &models,
          eld::graphics::ModelLibrary &modelLibrary,
          eld::graphics::TextureSystem &textureSystem);

  MapViewState build(const eld::map::MapIndexEntry &indexEntry) const;

private:
  const eld::region::RegionStore &loader_;
  const eld::floor::FloorStore &floors_;
  const eld::location::LocationStore &locations_;
  eld::model::ModelStore &models_;
  eld::graphics::ModelLibrary &modelLibrary_;
  eld::graphics::TextureSystem &textureSystem_;
};

} // namespace eld::elforge
