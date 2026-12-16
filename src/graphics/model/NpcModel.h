#pragma once

#include <optional>

#include "assets/model/Model.h"
#include "model/ModelStore.h"
#include "npc/NpcData.h"

namespace eld::graphics {

// Assemble the native body parts, preserving skin groups and texture mappings for animation.
std::optional<eld::assets::model::Model> prepareNpcModel(
    const eld::npc::NpcData& definition, const eld::assets::model::ModelStore& models);

}
