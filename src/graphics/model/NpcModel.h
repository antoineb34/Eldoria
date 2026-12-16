#pragma once

#include <optional>

#include "assets/model/Model.h"
#include "model/ModelStore.h"
#include "definition/npc/NpcDefinition.h"

namespace eld::graphics {

// Assemble the native body parts, preserving skin groups and texture mappings for animation.
std::optional<eld::assets::model::Model> prepareNpcModel(
    const eld::npc::NpcDefinition& definition, const eld::assets::model::ModelStore& models);

}
