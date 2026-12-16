#pragma once

#include "appearance/PlayerAppearanceBuilder.h"
#include "definition/item/ItemDefinition.h"

namespace eld::graphics {

class ItemAppearanceBuilder {
public:
    std::optional<assets::model::Model> buildInventory(
        const item::ItemDefinition& definition, const assets::model::ModelStore& models) const;

    bool hasEquippedModel(const item::ItemDefinition& definition, AppearanceGender gender) const;
    std::optional<assets::model::Model> buildEquipped(
        const item::ItemDefinition& definition, AppearanceGender gender,
        const identity_kit::IdentityKitStore& kits, const assets::model::ModelStore& models) const;

    // Attach every declared worn part to an existing body for runtime animation.
    std::optional<assets::model::Model> attachWornMale(
        const assets::model::Model& body, const item::ItemDefinition& definition,
        const assets::model::ModelStore& models) const;
};

}
