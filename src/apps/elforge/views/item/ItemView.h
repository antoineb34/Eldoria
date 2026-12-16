#pragma once

#include <optional>

#include "definition/identity_kit/IdentityKitStore.h"
#include "definition/item/ItemDefinition.h"
#include "assets/model/Model.h"
#include "model/ModelStore.h"

namespace eld::elforge {

enum class ItemViewGender { Male, Female };

class ItemView {
public:
  std::optional<eld::assets::model::Model>
  build(const eld::item::ItemDefinition &definition,
        const eld::assets::model::ModelStore &repository) const;

  bool hasEquippedModel(const eld::item::ItemDefinition &definition,
                        ItemViewGender gender) const;

  std::optional<eld::assets::model::Model>
  buildEquipped(const eld::item::ItemDefinition &definition, ItemViewGender gender,
                const eld::identity_kit::IdentityKitStore &identityKits,
                const eld::assets::model::ModelStore &repository) const;
};

} // namespace eld::elforge
