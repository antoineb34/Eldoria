#pragma once

#include <cstdint>

#include "floor/FloorLoader.h"
#include "location/LocationLoader.h"
#include "map/MapLoader.h"
#include "model/ModelStore.h"
#include "model/ModelLibrary.h"
#include "texture/TextureSystem.h"
#include "views/map/MapViewState.h"

namespace eld::elforge {

class MapView {
public:
  MapView(const eld::map::MapLoader &loader,
          const eld::floor::FloorLoader &floors,
          const eld::location::LocationLoader &locations,
          eld::model::ModelStore &models,
          eld::graphics::ModelLibrary &modelLibrary,
          eld::graphics::TextureSystem &textureSystem);

  MapViewState build(std::uint16_t regionId) const;

private:
  const eld::map::MapLoader &loader_;
  const eld::floor::FloorLoader &floors_;
  const eld::location::LocationLoader &locations_;
  eld::model::ModelStore &models_;
  eld::graphics::ModelLibrary &modelLibrary_;
  eld::graphics::TextureSystem &textureSystem_;
};

} // namespace eld::elforge
