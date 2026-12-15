#pragma once

#include <optional>

#include "identity_kit/IdentityKitData.h"
#include "model/NativeModel.h"
#include "model/ModelStore.h"

namespace eld::elforge {

class IdentityKitView {
public:
  std::optional<eld::model::NativeModel>
  build(const eld::identity_kit::IdentityKitData &definition,
        const eld::model::ModelStore &repository) const;
};

} // namespace eld::elforge
