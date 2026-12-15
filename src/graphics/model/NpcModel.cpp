#include "NpcModel.h"

#include <cstdint>
#include <utility>

namespace eld::graphics {

namespace {

void prepareMesh(eld::model::NativeModel &mesh,
                 const eld::npc::NpcData &definition) {
  for (eld::model::Vertex &vertex : mesh.vertices) {
    vertex.x = vertex.x * static_cast<float>(definition.scaleX) / 128.0f;

    vertex.y = vertex.y * static_cast<float>(definition.scaleY) / 128.0f;

    vertex.z = vertex.z * static_cast<float>(definition.scaleX) / 128.0f;
  }

  for (eld::model::Face &face : mesh.faces) {
    for (const eld::npc::NpcRecolor &recolor : definition.recolors) {
      if (face.color == recolor.source) {
        face.color = recolor.destination;
        break;
      }
    }
  }
}

void appendMesh(eld::model::NativeModel &destination,
                eld::model::NativeModel source) {
  const std::uint32_t vertexOffset =
      static_cast<std::uint32_t>(destination.vertices.size());

  const std::uint32_t mappingOffset =
      static_cast<std::uint32_t>(destination.textureMappings.size());

  for (eld::model::Face &face : source.faces) {
    face.a += vertexOffset;
    face.b += vertexOffset;
    face.c += vertexOffset;

    if (face.textureMappingIndex.has_value()) {
      *face.textureMappingIndex += mappingOffset;
    }
  }

  for (eld::model::TextureMapping &mapping : source.textureMappings) {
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

std::optional<eld::model::NativeModel>
prepareNpcModel(const eld::npc::NpcData &definition,
                const eld::model::ModelStore &repository) {
  eld::model::NativeModel combined;

  bool found = false;

  for (const std::uint16_t modelId : definition.modelIds) {
    std::optional<eld::model::NativeModel> model = repository.find(modelId);

    if (!model.has_value()) {
      continue;
    }

    prepareMesh(*model, definition);

    appendMesh(combined, std::move(*model));

    found = true;
  }

  return found ? std::optional{std::move(combined)} : std::nullopt;
}

} // namespace eld::graphics
