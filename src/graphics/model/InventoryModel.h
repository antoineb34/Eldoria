#pragma once

#include <optional>

#include "item/ItemData.h"
#include "model/ModelData.h"
#include "model/ModelLoader.h"

namespace eld::graphics {

void applyItemRecolors(eld::model::ModelData& model, const eld::item::ItemData& item);

std::optional<eld::model::ModelData> prepareInventoryModel(
    const eld::item::ItemData& item, const eld::model::ModelLoader& models);

} // namespace eld::graphics
