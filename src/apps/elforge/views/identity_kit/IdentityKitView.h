#pragma once

#include <optional>

#include "identity_kit/IdentityKitData.h"
#include "assets/model/Model.h"
#include "model/ModelStore.h"

namespace eld::elforge {

class IdentityKitView {
public:
  std::optional<eld::assets::model::Model>
  build(const eld::identity_kit::IdentityKitData &definition,
        const eld::assets::model::ModelStore &repository) const;
};

} // namespace eld::elforge
