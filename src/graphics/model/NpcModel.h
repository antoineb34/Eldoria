#pragma once

#include <optional>

#include "model/NativeModel.h"
#include "model/ModelStore.h"
#include "npc/NpcData.h"

namespace eld::graphics {

// Assemble the native body parts, preserving skin groups and texture mappings for animation.
std::optional<eld::model::NativeModel> prepareNpcModel(
    const eld::npc::NpcData& definition, const eld::model::ModelStore& models);

}
