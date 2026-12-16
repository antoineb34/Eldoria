#pragma once

#include <optional>

#include "identity_kit/IdentityKitStore.h"
#include "assets/model/Model.h"
#include "model/ModelStore.h"

namespace eld::client {

class PlayerAppearanceBuilder {
public:
    std::optional<eld::assets::model::Model>
    buildDefaultMale(
        const eld::identity_kit::IdentityKitStore& identityKits,
        const eld::assets::model::ModelStore& models
    ) const;

private:
    const eld::identity_kit::IdentityKitData*
    defaultKit(
        std::uint8_t bodyPartId,
        const eld::identity_kit::IdentityKitStore& identityKits
    ) const;

    void applyRecolors(
        eld::assets::model::Model& model,
        const eld::identity_kit::IdentityKitData& kit
    ) const;

    void appendModel(
        eld::assets::model::Model& destination,
        eld::assets::model::Model source
    ) const;
};

}
