#include "views/location/LocationView.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace eld::elforge {

namespace {

void prepareMesh(eld::assets::model::Model &mesh,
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

void appendMesh(eld::assets::model::Model &destination,
                eld::assets::model::Model source) {
  const std::uint32_t vertexOffset =
      static_cast<std::uint32_t>(destination.vertices.size());

  const std::uint32_t mappingOffset =
      static_cast<std::uint32_t>(destination.textureMappings.size());

  for (eld::assets::model::Face &face : source.faces) {
    face.a += vertexOffset;
    face.b += vertexOffset;
    face.c += vertexOffset;

    if (face.textureMappingIndex.has_value()) {
      *face.textureMappingIndex += mappingOffset;
    }
  }

  for (eld::assets::model::TextureMapping &mapping : source.textureMappings) {
    mapping.originVertex += vertexOffset;
    mapping.uVertex += vertexOffset;
    mapping.vVertex += vertexOffset;
  }

  destination.vertices.insert(destination.vertices.end(),
                              source.vertices.begin(), source.vertices.end());

  destination.faces.insert(destination.faces.end(), source.faces.begin(),
                           source.faces.end());

  destination.textureMappings.insert(destination.textureMappings.end(),
                                     source.textureMappings.begin(),
                                     source.textureMappings.end());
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

} // namespace

std::optional<eld::assets::model::Model> LocationView::buildAnimationSource(
    const eld::location::LocationDefinition &definition,
    const eld::assets::model::ModelStore &repository) const {
  eld::assets::model::Model combined;

  bool found = false;

  for (const std::uint16_t modelId : selectModels(definition)) {
    const auto source = repository.find(modelId);

    if (!source) {
      continue;
    }
    auto model = *source;

    appendMesh(combined, std::move(model));

    found = true;
  }

  return found ? std::optional{std::move(combined)} : std::nullopt;
}

void LocationView::prepareAnimatedMesh(
    const eld::location::LocationDefinition &definition,
    eld::assets::model::Model &mesh) const {
  prepareMesh(mesh, definition);
}

std::optional<eld::assets::model::Model>
LocationView::build(const eld::location::LocationDefinition &definition,
                    const eld::assets::model::ModelStore &repository) const {
  std::optional<eld::assets::model::Model> model =
      buildAnimationSource(definition, repository);

  if (!model.has_value()) {
    return std::nullopt;
  }

  prepareAnimatedMesh(definition, *model);

  return model;
}

} // namespace eld::elforge
