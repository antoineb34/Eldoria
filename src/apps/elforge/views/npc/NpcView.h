#pragma once

#include <optional>

#include "assets/model/Model.h"
#include "model/ModelStore.h"
#include "npc/NpcData.h"

namespace eld::elforge {

class NpcView {
public:
  std::optional<eld::assets::model::Model>
  build(const eld::npc::NpcData &definition,
        const eld::assets::model::ModelStore &repository) const;
};

} // namespace eld::elforge
