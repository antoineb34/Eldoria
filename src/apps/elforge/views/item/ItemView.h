#pragma once

#include <optional>

#include "identity_kit/IdentityKitStore.h"
#include "item/ItemData.h"
#include "assets/model/Model.h"
#include "model/ModelStore.h"

namespace eld::elforge {

enum class ItemViewGender { Male, Female };

class ItemView {
public:
  std::optional<eld::assets::model::Model>
  build(const eld::item::ItemData &definition,
        const eld::assets::model::ModelStore &repository) const;

  bool hasEquippedModel(const eld::item::ItemData &definition,
                        ItemViewGender gender) const;

  std::optional<eld::assets::model::Model>
  buildEquipped(const eld::item::ItemData &definition, ItemViewGender gender,
                const eld::identity_kit::IdentityKitStore &identityKits,
                const eld::assets::model::ModelStore &repository) const;
};

} // namespace eld::elforge
