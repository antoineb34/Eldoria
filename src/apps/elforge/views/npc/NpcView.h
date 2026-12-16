#pragma once

#include <optional>

#include "assets/model/Model.h"
#include "model/ModelStore.h"
#include "definition/npc/NpcDefinition.h"

namespace eld::elforge {

class NpcView {
public:
  std::optional<eld::assets::model::Model>
  build(const eld::npc::NpcDefinition &definition,
        const eld::assets::model::ModelStore &repository) const;
};

} // namespace eld::elforge
