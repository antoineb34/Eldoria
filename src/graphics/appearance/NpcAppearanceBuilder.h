#pragma once

#include <optional>

#include "assets/model/Model.h"
#include "model/ModelStore.h"
#include "definition/npc/NpcDefinition.h"

namespace eld::graphics {

class NpcAppearanceBuilder {
public:
    std::optional<assets::model::Model> build(
        const npc::NpcDefinition& definition, const assets::model::ModelStore& models) const;
};

}
