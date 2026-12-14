#pragma once

#include <optional>

#include "model/ModelData.h"
#include "model/ModelLoader.h"
#include "npc/NpcData.h"

namespace eld::graphics {

// Assemble the native body parts, preserving skin groups and texture mappings for animation.
std::optional<eld::model::ModelData> prepareNpcModel(
    const eld::npc::NpcData& definition, const eld::model::ModelLoader& models);

}
