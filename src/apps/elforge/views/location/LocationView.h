#pragma once

#include <optional>

#include "definition/location/LocationDefinition.h"
#include "assets/model/Model.h"
#include "model/ModelStore.h"

namespace eld::elforge {

class LocationView {
public:
  std::optional<eld::assets::model::Model>
  build(const eld::location::LocationDefinition &definition,
        const eld::assets::model::ModelStore &repository) const;

  std::optional<eld::assets::model::Model>
  buildAnimationSource(const eld::location::LocationDefinition &definition,
                       const eld::assets::model::ModelStore &repository) const;

  void prepareAnimatedMesh(const eld::location::LocationDefinition &definition,
                           eld::assets::model::Model &mesh) const;
};

} // namespace eld::elforge
