#include "views/npc/NpcView.h"

#include "model/NpcModel.h"

namespace eld::elforge {

std::optional<eld::model::NativeModel>
NpcView::build(const eld::npc::NpcData &definition,
               const eld::model::ModelStore &repository) const {
  return eld::graphics::prepareNpcModel(definition, repository);
}

} // namespace eld::elforge
