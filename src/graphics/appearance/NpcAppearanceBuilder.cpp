#include "appearance/NpcAppearanceBuilder.h"

#include "appearance/ModelAssembly.h"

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

} // namespace

std::optional<eld::assets::model::Model>
NpcAppearanceBuilder::build(const eld::npc::NpcDefinition &definition,
                const eld::assets::model::ModelStore &repository) const {
  eld::assets::model::Model combined;

  bool found = false;

  for (const std::uint16_t modelId : definition.modelIds) {
    const auto source = repository.find(modelId);

    if (!source) {
      continue;
    }
    auto model = *source;

    prepareMesh(model, definition);

    appendModelPart(combined, model);

    found = true;
  }

  return found ? std::optional{std::move(combined)} : std::nullopt;
}

} // namespace eld::graphics
