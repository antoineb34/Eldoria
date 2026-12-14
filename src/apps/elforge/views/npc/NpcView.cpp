#include "views/npc/NpcView.h"

#include "model/NpcModel.h"

namespace eld::elforge {

std::optional<eld::model::ModelData>
NpcView::build(const eld::npc::NpcData &definition,
               const eld::model::ModelLoader &repository) const {
  return eld::graphics::prepareNpcModel(definition, repository);
}

} // namespace eld::elforge
