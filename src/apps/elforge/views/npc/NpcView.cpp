#include "views/npc/NpcView.h"

#include "model/NpcModel.h"

namespace eld::elforge {

std::optional<eld::assets::model::Model>
NpcView::build(const eld::npc::NpcDefinition &definition,
               const eld::assets::model::ModelStore &repository) const {
  return eld::graphics::prepareNpcModel(definition, repository);
}

} // namespace eld::elforge
