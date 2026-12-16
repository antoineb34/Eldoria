#pragma once

#include <array>
#include <memory>
#include <optional>

#include "definition/identity_kit/IdentityKitStore.h"
#include "model/ModelStore.h"

namespace eld::graphics {

enum class AppearanceGender { Male, Female };

class PlayerAppearanceBuilder {
public:
    std::shared_ptr<const identity_kit::IdentityKitDefinition> defaultKit(
        std::uint8_t bodyPartId, const identity_kit::IdentityKitStore& kits) const;

    std::optional<assets::model::Model> buildDefault(
        const identity_kit::IdentityKitStore& kits, const assets::model::ModelStore& models,
        AppearanceGender gender = AppearanceGender::Male, const std::array<bool, 7>& hiddenParts = {}) const;

    std::optional<assets::model::Model> buildKit(
        const identity_kit::IdentityKitDefinition& kit, const assets::model::ModelStore& models) const;
};

}
