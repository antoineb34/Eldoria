#pragma once

#include <optional>

#include "definition/identity_kit/IdentityKitDefinition.h"
#include "assets/model/Model.h"
#include "model/ModelStore.h"

namespace eld::elforge {

class IdentityKitView {
public:
  std::optional<eld::assets::model::Model>
  build(const eld::identity_kit::IdentityKitDefinition &definition,
        const eld::assets::model::ModelStore &repository) const;
};

} // namespace eld::elforge
