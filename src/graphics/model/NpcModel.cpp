#include "NpcModel.h"

#include <cstdint>
#include <utility>

namespace eld::graphics {

namespace {

void prepareMesh(eld::assets::model::Model &mesh,
                 const eld::npc::NpcDefinition &definition) {
  for (eld::assets::model::Vertex &vertex : mesh.vertices) {
    vertex.x = vertex.x * static_cast<float>(definition.scaleX) / 128.0f;

    vertex.y = vertex.y * static_cast<float>(definition.scaleY) / 128.0f;

    vertex.z = vertex.z * static_cast<float>(definition.scaleX) / 128.0f;
  }

  for (eld::assets::model::Face &face : mesh.faces) {
    for (const eld::npc::NpcRecolor &recolor : definition.recolors) {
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

} // namespace

std::optional<eld::assets::model::Model>
prepareNpcModel(const eld::npc::NpcDefinition &definition,
                const eld::assets::model::ModelStore &repository) {
  eld::assets::model::Model combined;

  bool found = false;

  for (const std::uint16_t modelId : definition.modelIds) {
    const auto source = repository.find(modelId);

    if (!source) {
      continue;
    }
    auto model = *source;

    prepareMesh(model, definition);

    appendMesh(combined, std::move(model));

    found = true;
  }

  return found ? std::optional{std::move(combined)} : std::nullopt;
}

} // namespace eld::graphics
