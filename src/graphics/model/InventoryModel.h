#pragma once

#include <optional>

#include "item/ItemData.h"
#include "model/ModelData.h"
#include "model/ModelLoader.h"

namespace eld::graphics {

void applyItemRecolors(eld::model::ModelData& model, const eld::item::ItemData& item);

std::optional<eld::model::ModelData> prepareInventoryModel(
    const eld::item::ItemData& item, const eld::model::ModelLoader& models);

// Attach the cache-authored worn item with its native skin labels for player animation.
std::optional<eld::model::ModelData> prepareWornMaleModel(
    const eld::model::ModelData& body, const eld::item::ItemData& item,
    const eld::model::ModelLoader& models);

} // namespace eld::graphics
