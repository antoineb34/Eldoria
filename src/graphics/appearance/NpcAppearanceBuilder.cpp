#include "appearance/NpcAppearanceBuilder.h"

#include "appearance/ModelAssembly.h"
#include "render/picking/ScenePicker.h"

#include <cstdint>
#include <stdexcept>
#include <utility>

namespace eld::graphics {
namespace {

void prepareMesh(assets::model::Model& mesh, const npc::NpcDefinition& definition,
                 std::uint16_t slot, bool dialogueHead) {
    for (auto& vertex : mesh.vertices) {
        vertex.x = vertex.x * static_cast<float>(definition.scaleX) / 128.0f;
        vertex.y = vertex.y * static_cast<float>(definition.scaleY) / 128.0f;
        vertex.z = vertex.z * static_cast<float>(definition.scaleX) / 128.0f;
    }

    for (auto& face : mesh.faces) {
        if (face.provenance) {
            face.provenance->npcSlot = slot;
            face.provenance->dialogueHead = dialogueHead;
        }
        for (const auto& recolor : definition.recolors) {
            if (face.color == recolor.source) {
                face.color = recolor.destination;
                break;
            }
        }
    }
}

}

std::optional<assets::model::Model> NpcAppearanceBuilder::build(
    const npc::NpcDefinition& definition, const assets::model::ModelStore& repository,
    bool dialogueHead, const NpcModelOverrides& overrides) const {
    assets::model::Model combined;
    bool found = false;
    const auto& ids = dialogueHead ? definition.headModelIds : definition.modelIds;
    for (std::size_t slot = 0; slot < ids.size(); ++slot) {
        if (!std::in_range<std::uint16_t>(slot))
            throw std::invalid_argument("NPC model slot exceeds the supported index range");
        const auto index = static_cast<std::uint16_t>(slot);
        const auto replacement = overrides.find({dialogueHead, index});
        const auto source = replacement == overrides.end() ? repository.find(ids[slot]) : replacement->second.model;
        if (!source) continue;

        auto model = *source;
        if (replacement != overrides.end()) {
            // Compiled working copies need source indices for their own current topology.
            for (std::size_t i = 0; i < model.faces.size(); ++i) {
                auto& face = model.faces[i];
                face.provenance = assets::model::FaceProvenance{ids[slot], static_cast<std::uint32_t>(i), face.color};
            }
        }
        prepareMesh(model, definition, index, dialogueHead);
        appendModelPart(combined, model);
        found = true;
    }
    return found ? std::optional{std::move(combined)} : std::nullopt;
}

std::optional<NpcSurface> npcSurface(const assets::model::Model& assembled, std::size_t combinedFace) {
    if (combinedFace >= assembled.faces.size() || !std::in_range<std::uint32_t>(combinedFace))
        return std::nullopt;
    const auto& face = assembled.faces[combinedFace];
    const auto& source = face.provenance;
    if (!source || !source->npcSlot) return std::nullopt;
    return NpcSurface{source->dialogueHead, *source->npcSlot, source->modelId, source->faceIndex,
        static_cast<std::uint32_t>(combinedFace), source->originalColor, face.color, face.textureId, face.alpha};
}

std::optional<NpcSurface> npcSurface(const assets::model::Model& assembled, const render::RenderScene& scene,
                                     const render::ScenePickHit& hit, std::size_t expectedObject) {
    if (hit.objectIndex != expectedObject || hit.objectIndex >= scene.objects.size()) return std::nullopt;
    const auto& object = scene.objects[hit.objectIndex];
    if (!object.visible || object.overlay || !object.model || hit.meshIndex >= object.model->meshes.size())
        return std::nullopt;
    const auto& mesh = object.model->meshes[hit.meshIndex];
    if (hit.firstIndex % 3 || hit.firstIndex >= mesh.indices.size() ||
        hit.firstIndex / 3 >= mesh.sourceFaceIds.size()) return std::nullopt;

    auto result = npcSurface(assembled, mesh.sourceFaceIds[hit.firstIndex / 3]);
    if (!result) return std::nullopt;
    result->meshIndex = hit.meshIndex;
    for (const auto& section : mesh.sections) {
        if (hit.firstIndex >= section.firstIndex && hit.firstIndex - section.firstIndex < section.indexCount) {
            result->materialIndex = section.materialIndex;
            return result;
        }
    }
    return mesh.sections.empty() ? result : std::nullopt;
}

}
