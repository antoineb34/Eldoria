#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>

#include "definition/location/LocationDefinition.h"
#include "model/ModelStore.h"
#include "model/ModelLibrary.h"
#include "world/location/Location.h"

namespace eld::graphics {

class LocationModelBuilder {
public:
    LocationModelBuilder(
        const eld::assets::model::ModelStore& models,
        ModelLibrary& modelLibrary
    );

    std::shared_ptr<const eld::render::RenderModel> build(
        const eld::world::Location& location,
        std::uint8_t modelType,
        int modelRotation
    );

    std::size_t createdVariants() const;
    std::size_t missingModels() const;

private:
    struct VariantKey {
        std::uint16_t locationId = 0;
        std::uint8_t modelType = 0;
        std::uint8_t modelRotation = 0;

        bool operator==(
            const VariantKey&
        ) const = default;
    };

    struct VariantKeyHash {
        std::size_t operator()(
            const VariantKey& key
        ) const;
    };

    const eld::assets::model::ModelStore& models_;
    ModelLibrary& modelLibrary_;

    std::unordered_map<
        VariantKey,
        std::shared_ptr<const eld::render::RenderModel>,
        VariantKeyHash
    > variants_;

    std::size_t createdVariants_ = 0;
    std::size_t missingModels_ = 0;
};

}
