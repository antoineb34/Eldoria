#pragma once

#include <optional>

#include "model/NativeModel.h"
#include "model/ModelStore.h"
#include "npc/NpcData.h"

namespace eld::elforge {

class NpcView {
public:
  std::optional<eld::model::NativeModel>
  build(const eld::npc::NpcData &definition,
        const eld::model::ModelStore &repository) const;
};

} // namespace eld::elforge
