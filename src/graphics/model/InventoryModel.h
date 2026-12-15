#pragma once

#include <optional>

#include "item/ItemData.h"
#include "model/NativeModel.h"
#include "model/ModelStore.h"

namespace eld::graphics {

void applyItemRecolors(eld::model::NativeModel& model, const eld::item::ItemData& item);

std::optional<eld::model::NativeModel> prepareInventoryModel(
    const eld::item::ItemData& item, const eld::model::ModelStore& models);

// Attach the cache-authored worn item with its native skin labels for player animation.
std::optional<eld::model::NativeModel> prepareWornMaleModel(
    const eld::model::NativeModel& body, const eld::item::ItemData& item,
    const eld::model::ModelStore& models);

} // namespace eld::graphics
