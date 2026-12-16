#pragma once

#include <optional>

#include "item/ItemData.h"
#include "assets/model/Model.h"
#include "model/ModelStore.h"

namespace eld::graphics {

void applyItemRecolors(eld::assets::model::Model& model, const eld::item::ItemData& item);

std::optional<eld::assets::model::Model> prepareInventoryModel(
    const eld::item::ItemData& item, const eld::assets::model::ModelStore& models);

// Attach the cache-authored worn item with its native skin labels for player animation.
std::optional<eld::assets::model::Model> prepareWornMaleModel(
    const eld::assets::model::Model& body, const eld::item::ItemData& item,
    const eld::assets::model::ModelStore& models);

} // namespace eld::graphics
