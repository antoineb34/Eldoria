#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "assets/model/Model.h"
#include "model/ModelStore.h"
#include "definition/npc/NpcDefinition.h"

namespace eld::render {
struct RenderScene;
struct ScenePickHit;
}

namespace eld::graphics {

// A private working copy replaces exactly one reference until native IDs are allocated.
struct NpcModelOverride {
    std::string draft;
    std::shared_ptr<const assets::model::Model> model;
};
using NpcModelOverrides = std::map<std::pair<bool, std::uint16_t>, NpcModelOverride>;

class NpcAppearanceBuilder {
public:
    std::optional<assets::model::Model> build(
        const npc::NpcDefinition& definition, const assets::model::ModelStore& models,
        bool dialogueHead = false, const NpcModelOverrides& overrides = {}) const;
};

// Native face and occurrence identity survive NPC recoloring, assembly and posing.
// The render material and mesh refer to the submitted frame when resolving a hit.
struct NpcSurface {
    bool dialogueHead;
    std::uint16_t slot, modelId;
    std::uint32_t faceIndex, combinedFace;
    std::uint16_t originalColor, color;
    std::optional<std::uint16_t> textureId;
    std::uint8_t alpha;
    std::size_t meshIndex = 0;
    std::optional<std::uint32_t> materialIndex = std::nullopt;
};

std::optional<NpcSurface> npcSurface(
    const assets::model::Model& assembled, std::size_t combinedFace);

std::optional<NpcSurface> npcSurface(
    const assets::model::Model& assembled, const render::RenderScene& scene,
    const render::ScenePickHit& hit, std::size_t expectedObject = 0);

}
