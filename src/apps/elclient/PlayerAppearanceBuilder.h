#pragma once

#include <optional>

#include "identity_kit/IdentityKitStore.h"
#include "model/NativeModel.h"
#include "model/ModelStore.h"

namespace eld::client {

class PlayerAppearanceBuilder {
public:
    std::optional<eld::model::NativeModel>
    buildDefaultMale(
        const eld::identity_kit::IdentityKitStore& identityKits,
        const eld::model::ModelStore& models
    ) const;

private:
    const eld::identity_kit::IdentityKitData*
    defaultKit(
        std::uint8_t bodyPartId,
        const eld::identity_kit::IdentityKitStore& identityKits
    ) const;

    void applyRecolors(
        eld::model::NativeModel& model,
        const eld::identity_kit::IdentityKitData& kit
    ) const;

    void appendModel(
        eld::model::NativeModel& destination,
        eld::model::NativeModel source
    ) const;
};

}
