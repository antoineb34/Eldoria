#include "appearance/LocationAppearanceBuilder.h"

#include "appearance/ModelAssembly.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace eld::graphics {

namespace {

std::vector<std::uint16_t>
modelIdsForType(
    const eld::location::LocationDefinition& definition,
    std::uint8_t modelType
) {
    const bool typed =
        std::any_of(
            definition.models.begin(),
            definition.models.end(),
            [](
                const eld::location::LocationModel& model
            ) {
                return model.type.has_value();
            }
        );


    if (typed) {
        for (
            const auto& model :
            definition.models
        ) {
            if (
                model.type.has_value() &&
                *model.type == modelType
            ) {
                return {
                    model.id
                };
            }
        }

        return {};
    }


    // Untyped model lists are classic type-10 locations.
    if (modelType != 10) {
        return {};
    }


    std::vector<std::uint16_t> ids;

    ids.reserve(
        definition.models.size()
    );


    for (
        const auto& model :
        definition.models
    ) {
        ids.push_back(
            model.id
        );
    }


    return ids;
}

eld::assets::model::Model combineMeshes(
    const std::vector<
        eld::assets::model::Model
    >& meshes
) {
    eld::assets::model::Model result;


    std::size_t vertexCount = 0;
    std::size_t faceCount = 0;
    std::size_t mappingCount = 0;


    for (
        const auto& mesh :
        meshes
    ) {
        vertexCount +=
            mesh.vertices.size();

        faceCount +=
            mesh.faces.size();

        mappingCount +=
            mesh.textureMappings.size();
    }


    result.vertices.reserve(
        vertexCount
    );

    result.faces.reserve(
        faceCount
    );

    result.textureMappings.reserve(
        mappingCount
    );


    for (const auto& mesh : meshes) {
        appendModelPart(result, mesh);
    }

    return result;
}

void mirrorModel(
    eld::assets::model::Model& mesh
) {
    for (
        auto& vertex :
        mesh.vertices
    ) {
        vertex.z =
            -vertex.z;
    }


    // Reflection reverses triangle winding.
    for (
        auto& face :
        mesh.faces
    ) {
        std::swap(
            face.a,
            face.c
        );
    }
}

void rotateY90(
    eld::assets::model::Model& mesh
) {
    for (
        auto& vertex :
        mesh.vertices
    ) {
        const float x =
            vertex.x;

        vertex.x =
            vertex.z;

        vertex.z =
            -x;
    }
}

void recolor(
    eld::assets::model::Model& mesh,
    const eld::location::LocationDefinition& definition
) {
    for (
        const auto& recolor :
        definition.recolors
    ) {
        for (
            auto& face :
            mesh.faces
        ) {
            if (
                face.color ==
                recolor.source
            ) {
                face.color =
                    recolor.destination;
            }
        }
    }
}

void scaleAndTranslate(
    eld::assets::model::Model& mesh,
    const eld::location::LocationDefinition& definition
) {
    constexpr int BaseScale =
        128;


    for (
        auto& vertex :
        mesh.vertices
    ) {
        const int x =
            static_cast<int>(
                vertex.x
            );

        const int y =
            static_cast<int>(
                vertex.y
            );

        const int z =
            static_cast<int>(
                vertex.z
            );


        vertex.x =
            static_cast<float>(
                x *
                    static_cast<int>(
                        definition.scaleX
                    ) /
                    BaseScale +
                static_cast<int>(
                    definition.offsetX
                )
            );

        vertex.y =
            static_cast<float>(
                y *
                    static_cast<int>(
                        definition.scaleY
                    ) /
                    BaseScale +
                static_cast<int>(
                    definition.offsetY
                )
            );

        vertex.z =
            static_cast<float>(
                z *
                    static_cast<int>(
                        definition.scaleZ
                    ) /
                    BaseScale +
                static_cast<int>(
                    definition.offsetZ
                )
            );
    }
}

eld::assets::model::Model transformModel(
    eld::assets::model::Model mesh,

    const eld::location::LocationDefinition& definition,

    int modelRotation
) {
    const bool mirrored =
        definition.rotated ^
        (modelRotation > 3);


    if (mirrored) {
        mirrorModel(
            mesh
        );
    }


    const int turns =
        modelRotation & 3;


    for (
        int turn = 0;
        turn < turns;
        ++turn
    ) {
        rotateY90(
            mesh
        );
    }


    recolor(
        mesh,
        definition
    );


    scaleAndTranslate(
        mesh,
        definition
    );


    return mesh;
}

void prepareInspectorMesh(eld::assets::model::Model &mesh,
                 const eld::location::LocationDefinition &definition) {
  for (eld::assets::model::Vertex &vertex : mesh.vertices) {
    vertex.x = vertex.x * static_cast<float>(definition.scaleX) / 128.0f +
               static_cast<float>(definition.offsetX);

    vertex.y = vertex.y * static_cast<float>(definition.scaleY) / 128.0f +
               static_cast<float>(definition.offsetY);

    vertex.z = vertex.z * static_cast<float>(definition.scaleZ) / 128.0f +
               static_cast<float>(definition.offsetZ);
  }

  for (eld::assets::model::Face &face : mesh.faces) {
    for (const eld::location::LocationRecolor &recolor : definition.recolors) {
      if (face.color == recolor.source) {
        face.color = recolor.destination;
        break;
      }
    }
  }
}

std::vector<std::uint16_t>
selectModels(const eld::location::LocationDefinition &definition) {
  std::vector<std::uint16_t> ids;

  bool hasTypedModels = false;

  for (const eld::location::LocationModel &model : definition.models) {
    if (model.type.has_value()) {
      hasTypedModels = true;
      break;
    }
  }

  if (!hasTypedModels) {
    for (const eld::location::LocationModel &model : definition.models) {
      ids.push_back(model.id);
    }

    return ids;
  }

  for (const eld::location::LocationModel &model : definition.models) {
    if (model.type.has_value() && *model.type == 10) {
      ids.push_back(model.id);
      return ids;
    }
  }

  if (!definition.models.empty()) {
    ids.push_back(definition.models.front().id);
  }

  return ids;
}


}


std::size_t
LocationAppearanceBuilder::VariantKeyHash::operator()(
    const VariantKey& key
) const {
    return
        static_cast<std::size_t>(
            key.locationId
        ) |
        (
            static_cast<std::size_t>(
                key.modelType
            ) << 16U
        ) |
        (
            static_cast<std::size_t>(
                key.modelRotation
            ) << 24U
        );
}


LocationAppearanceBuilder::LocationAppearanceBuilder(
    const eld::assets::model::ModelStore& models,
    ModelLibrary& modelLibrary
)
    : models_(models),
      modelLibrary_(modelLibrary) {
}


std::shared_ptr<const eld::render::RenderModel>
LocationAppearanceBuilder::build(
    std::uint16_t locationId,
    const location::LocationDefinition& definition,
    std::uint8_t modelType,
    int modelRotation,
    const std::function<void(assets::model::Model&)>& placement
) {
    const VariantKey key{
        locationId,
        modelType,
        static_cast<std::uint8_t>(
            modelRotation & 7
        )
    };


    // Placement-specific geometry is built for the caller and does not enter the definition cache.
    if (!placement) {
        const auto cached =
            variants_.find(
                key
            );

        if (
            cached !=
            variants_.end()
        ) {
            return cached->second;
        }
    }


    const auto sourceIds =
        modelIdsForType(
            definition,
            modelType
        );

    if (sourceIds.empty()) {
        return {};
    }


    std::vector<eld::assets::model::Model>
        sourceMeshes;

    sourceMeshes.reserve(
        sourceIds.size()
    );


    for (
        const auto sourceId :
        sourceIds
    ) {
        if (!models_.contains(sourceId)) {
            ++missingModels_;
            return {};
        }

        sourceMeshes.push_back(
            *models_.read(sourceId)
        );
    }


    auto mesh =
        sourceMeshes.size() == 1
            ? std::move(
                sourceMeshes.front()
            )
            : combineMeshes(
                sourceMeshes
            );


    mesh =
        transformModel(
            std::move(mesh),
            definition,
            modelRotation
        );


    if (placement) placement(mesh);
    const auto model = modelLibrary_.create(mesh);


    if (!placement) {
        variants_.emplace(
            key,
            model
        );
    }


    ++createdVariants_;

    return model;
}


std::size_t
LocationAppearanceBuilder::createdVariants() const {
    return createdVariants_;
}


std::size_t
LocationAppearanceBuilder::missingModels() const {
    return missingModels_;
}

std::optional<eld::assets::model::Model> LocationAppearanceBuilder::buildAnimationSource(
    const eld::location::LocationDefinition &definition,
    const eld::assets::model::ModelStore &repository) {
  eld::assets::model::Model combined;

  bool found = false;

  for (const std::uint16_t modelId : selectModels(definition)) {
    const auto source = repository.find(modelId);

    if (!source) {
      continue;
    }
    appendModelPart(combined, *source);

    found = true;
  }

  return found ? std::optional{std::move(combined)} : std::nullopt;
}

void LocationAppearanceBuilder::prepareAnimatedMesh(
    const eld::location::LocationDefinition &definition,
    eld::assets::model::Model &mesh) {
  prepareInspectorMesh(mesh, definition);
}

std::optional<eld::assets::model::Model>
LocationAppearanceBuilder::buildPreview(const eld::location::LocationDefinition &definition,
                    const eld::assets::model::ModelStore &repository) {
  std::optional<eld::assets::model::Model> model =
      buildAnimationSource(definition, repository);

  if (!model.has_value()) {
    return std::nullopt;
  }

  prepareAnimatedMesh(definition, *model);

  return model;
}


}
