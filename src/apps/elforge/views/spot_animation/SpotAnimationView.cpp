#include "views/spot_animation/SpotAnimationView.h"

#include <cstddef>

namespace eld::elforge {

namespace {

void rotate90Degrees(
    eld::assets::model::Model& mesh
) {
    for (eld::assets::model::Vertex& vertex : mesh.vertices) {
        const float x = vertex.x;
        vertex.x = vertex.z;
        vertex.z = -x;
    }
}

}

std::optional<eld::assets::model::Model>
SpotAnimationView::buildAnimationSource(
    const eld::spot_animation::SpotAnimationDefinition& definition,
    const eld::assets::model::ModelStore& repository
) const {
    if (!definition.modelId.has_value()) {
        return std::nullopt;
    }

    const auto model = repository.find(*definition.modelId);
    return model ? std::optional{*model} : std::nullopt;
}

void SpotAnimationView::prepareAnimatedMesh(
    const eld::spot_animation::SpotAnimationDefinition& definition,
    eld::assets::model::Model& mesh
) const {
    for (eld::assets::model::Vertex& vertex : mesh.vertices) {
        vertex.x =
            vertex.x *
            static_cast<float>(definition.scaleX) /
            128.0f;

        vertex.y =
            vertex.y *
            static_cast<float>(definition.scaleY) /
            128.0f;

        vertex.z =
            vertex.z *
            static_cast<float>(definition.scaleX) /
            128.0f;
    }

    for (eld::assets::model::Face& face : mesh.faces) {
        for (
            std::size_t index = 0;
            index < definition.recolorSources.size();
            ++index
        ) {
            if (
                definition.recolorSources[index].has_value() &&
                definition.recolorDestinations[index].has_value() &&
                face.color ==
                    *definition.recolorSources[index]
            ) {
                face.color =
                    *definition.recolorDestinations[index];
                break;
            }
        }
    }

    if (definition.rotation == 90) {
        rotate90Degrees(mesh);
    }
    else if (definition.rotation == 180) {
        rotate90Degrees(mesh);
        rotate90Degrees(mesh);
    }
    else if (definition.rotation == 270) {
        rotate90Degrees(mesh);
        rotate90Degrees(mesh);
        rotate90Degrees(mesh);
    }
}

std::optional<eld::assets::model::Model>
SpotAnimationView::build(
    const eld::spot_animation::SpotAnimationDefinition& definition,
    const eld::assets::model::ModelStore& repository
) const {
    std::optional<eld::assets::model::Model> model =
        buildAnimationSource(
            definition,
            repository
        );

    if (!model.has_value()) {
        return std::nullopt;
    }

    prepareAnimatedMesh(
        definition,
        *model
    );

    return model;
}

}
