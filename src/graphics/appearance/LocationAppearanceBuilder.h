#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <memory>
#include <unordered_map>

#include "definition/location/LocationDefinition.h"
#include "model/ModelStore.h"
#include "model/ModelLibrary.h"

namespace eld::graphics {

class LocationAppearanceBuilder {
public:
    LocationAppearanceBuilder(
        const eld::assets::model::ModelStore& models,
        ModelLibrary& modelLibrary
    );

    std::shared_ptr<const eld::render::RenderModel> build(
        std::uint16_t locationId,
        const location::LocationDefinition& definition,
        std::uint8_t modelType,
        int modelRotation,
        const std::function<void(assets::model::Model&)>& placement = {}
    );

    // The inspector uses unrotated, floating-point scaling and its native model-type fallback.
    static std::optional<assets::model::Model> buildPreview(
        const location::LocationDefinition& definition, const assets::model::ModelStore& models);
    static std::optional<assets::model::Model> buildAnimationSource(
        const location::LocationDefinition& definition, const assets::model::ModelStore& models);
    static void prepareAnimatedMesh(const location::LocationDefinition& definition, assets::model::Model& mesh);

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
