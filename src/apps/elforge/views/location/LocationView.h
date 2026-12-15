#pragma once

#include <optional>

#include "location/LocationData.h"
#include "model/NativeModel.h"
#include "model/ModelStore.h"

namespace eld::elforge {

class LocationView {
public:
  std::optional<eld::model::NativeModel>
  build(const eld::location::LocationData &definition,
        const eld::model::ModelStore &repository) const;

  std::optional<eld::model::NativeModel>
  buildAnimationSource(const eld::location::LocationData &definition,
                       const eld::model::ModelStore &repository) const;

  void prepareAnimatedMesh(const eld::location::LocationData &definition,
                           eld::model::NativeModel &mesh) const;
};

} // namespace eld::elforge
