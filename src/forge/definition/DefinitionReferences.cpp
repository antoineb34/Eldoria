#include "definition/DefinitionReferences.h"

#include <array>
#include <unordered_map>

#include "archive/ArchiveReader.h"
#include "definition/identity_kit/IdentityKitStore.h"
#include "definition/item/ItemStore.h"
#include "definition/location/LocationStore.h"
#include "definition/npc/NpcStore.h"
#include "definition/sequence/SequenceStore.h"
#include "definition/varbit/VarbitStore.h"
#include "definition/varp/VarpStore.h"
#include "image/texture/TextureStore.h"
#include "animation/FrameStore.h"
#include "model/ModelStore.h"

namespace eld::forge {
namespace {

using Asset = DefinitionReferenceFamily;
using Reference = DefinitionReferenceTarget;
using References = std::vector<DefinitionReference>;

constexpr std::array Names{"model", "texture", "identity kit", "item", "location", "NPC",
                           "sequence", "frame", "varbit", "varp"};

void add(References& result, std::string field, Asset asset, std::optional<std::uint16_t> id) {
    if (id) result.emplace_back(std::move(field), Reference{asset, *id});
}

template<class Range>
void addList(References& result, std::string_view field, Asset asset, const Range& ids) {
    for (std::size_t index = 0; index < ids.size(); ++index) {
        add(result, std::string(field) + "[" + std::to_string(index) + "]", asset, ids[index]);
    }
}

template<class Definition>
References references(const Definition&) { return {}; }

References references(const floor::FloorDefinition& value) {
    References result;
    add(result, "textureId", Asset::Texture, value.textureId);
    return result;
}

References references(const identity_kit::IdentityKitDefinition& value) {
    References result;
    addList(result, "modelIds", Asset::Model, value.modelIds);
    addList(result, "headModelIds", Asset::Model, value.headModelIds);
    return result;
}

References references(const item::ItemDefinition& value) {
    References result;
    add(result, "inventoryModelId", Asset::Model, value.inventoryModelId);
    addList(result, "maleModelIds", Asset::Model, value.maleModelIds);
    addList(result, "femaleModelIds", Asset::Model, value.femaleModelIds);
    addList(result, "maleHeadModelIds", Asset::Model, value.maleHeadModelIds);
    addList(result, "femaleHeadModelIds", Asset::Model, value.femaleHeadModelIds);
    add(result, "noteItemId", Asset::Item, value.noteItemId);
    add(result, "noteTemplateId", Asset::Item, value.noteTemplateId);
    for (std::size_t index = 0; index < value.stackVariants.size(); ++index) {
        add(result, "stackVariants[" + std::to_string(index) + "].itemId", Asset::Item, value.stackVariants[index].itemId);
    }
    return result;
}

References references(const location::LocationDefinition& value) {
    References result;
    for (std::size_t index = 0; index < value.models.size(); ++index) {
        add(result, "models[" + std::to_string(index) + "].id", Asset::Model, value.models[index].id);
    }
    add(result, "animationId", Asset::Sequence, value.animationId);
    add(result, "morphVarbitId", Asset::Varbit, value.morphVarbitId);
    add(result, "morphVarpId", Asset::Varp, value.morphVarpId);
    addList(result, "morphIds", Asset::Location, value.morphIds);
    add(result, "morphFallbackId", Asset::Location, value.morphFallbackId);
    return result;
}

References references(const npc::NpcDefinition& value) {
    References result;
    addList(result, "modelIds", Asset::Model, value.modelIds);
    addList(result, "headModelIds", Asset::Model, value.headModelIds);
    addList(result, "additionalModelIds", Asset::Model, value.additionalModelIds);
    add(result, "idleAnimationId", Asset::Sequence, value.idleAnimationId);
    add(result, "walkAnimationId", Asset::Sequence, value.walkAnimationId);
    add(result, "turnAroundAnimationId", Asset::Sequence, value.turnAroundAnimationId);
    add(result, "turnRightAnimationId", Asset::Sequence, value.turnRightAnimationId);
    add(result, "turnLeftAnimationId", Asset::Sequence, value.turnLeftAnimationId);
    add(result, "morphVarbitId", Asset::Varbit, value.morphVarbitId);
    add(result, "morphVarpId", Asset::Varp, value.morphVarpId);
    const std::span morphs(value.morphIds);
    if (value.hasMorphFallback && !morphs.empty()) {
        addList(result, "morphIds", Asset::Npc, morphs.first(morphs.size() - 1));
        add(result, "morphIds[" + std::to_string(morphs.size() - 1) + "] (fallback)", Asset::Npc, morphs.back());
    } else {
        addList(result, "morphIds", Asset::Npc, morphs);
    }
    return result;
}

References references(const sequence::SequenceDefinition& value) {
    References result;
    for (std::size_t index = 0; index < value.frames.size(); ++index) {
        const auto field = "frames[" + std::to_string(index) + "]";
        add(result, field + ".primaryFrameId", Asset::Frame, value.frames[index].primaryFrameId);
        add(result, field + ".secondaryFrameId", Asset::Frame, value.frames[index].secondaryFrameId);
    }
    // The two hand overrides store appearance slots. Zero clears the hand.
    // Appearance values start at 256 for kits and at 512 for items.
    const auto hand = [&](std::string field, std::optional<std::uint16_t> slot) {
        if (!slot || *slot == 0) return;
        if (*slot >= 512) {
            add(result, std::move(field), Asset::Item, static_cast<std::uint16_t>(*slot - 512));
        } else if (*slot >= 256) {
            add(result, std::move(field), Asset::IdentityKit, static_cast<std::uint16_t>(*slot - 256));
        } else {
            add(result, std::move(field), Asset::Count, slot);
        }
    };
    hand("shieldItemId", value.shieldItemId);
    hand("weaponItemId", value.weaponItemId);
    return result;
}

References references(const spot_animation::SpotAnimationDefinition& value) {
    References result;
    add(result, "modelId", Asset::Model, value.modelId);
    add(result, "sequenceId", Asset::Sequence, value.sequenceId);
    return result;
}

References references(const varbit::VarbitDefinition& value) {
    References result;
    add(result, "varpId", Asset::Varp, value.varpId);
    return result;
}

class ReferenceLookup {
public:
    explicit ReferenceLookup(const cache::Cache& cache) : cache_(cache) {}

    bool contains(Reference reference) {
        switch (reference.asset) {
        case Asset::Model:
            if (!models_) models_.emplace(cache_);
            return models_->contains(reference.id);
        case Asset::Texture:
            if (!textures_) textures_.emplace(cache_);
            return textures_->contains(reference.id);
        case Asset::IdentityKit: return contains<identity_kit::IdentityKitStore>(reference);
        case Asset::Item: return contains<item::ItemStore>(reference);
        case Asset::Location: return contains<location::LocationStore>(reference);
        case Asset::Npc: return contains<npc::NpcStore>(reference);
        case Asset::Sequence: return contains<sequence::SequenceStore>(reference);
        case Asset::Frame:
            if (!frames_) frames_.emplace(cache_);
            return frames_->findFrame(reference.id).has_value();
        case Asset::Varbit: return contains<varbit::VarbitStore>(reference);
        case Asset::Varp: return contains<varp::VarpStore>(reference);
        case Asset::Count: return false;
        }
        return false;
    }

private:
    template<class Store>
    bool contains(Reference reference) {
        if (!configuration_) {
            configuration_ = std::make_shared<const archive::Archive>(
                archive::ArchiveReader{}.read(cache_.open(cache::IndexId::Config), 2));
        }
        auto& count = counts_[static_cast<std::size_t>(reference.asset)];
        if (!count) count = Store(cache_, configuration_).count();
        return reference.id < *count;
    }

    const cache::Cache& cache_;
    std::shared_ptr<const archive::Archive> configuration_;
    std::optional<assets::model::ModelStore> models_;
    std::optional<assets::image::TextureStore> textures_;
    std::optional<assets::animation::FrameStore> frames_;
    std::array<std::optional<std::size_t>, static_cast<std::size_t>(Asset::Count)> counts_;
};

}

std::vector<DefinitionReference> definitionReferences(const DefinitionDraft& draft) {
    return std::visit([](const auto& value) { return references(value); }, draft);
}

std::vector<ResolvedDefinitionReference> inspectDefinitionReferences(const cache::Cache& cache,
                                                                    const DefinitionDraft& draft) {
    ReferenceLookup lookup(cache);
    std::vector<ResolvedDefinitionReference> result;
    for (auto [field,target] : definitionReferences(draft)) {
        ResolvedDefinitionReference reference{std::move(field),target,false,{}};
        try {
            reference.present = lookup.contains(target);
        } catch (const std::exception& error) {
            reference.error = error.what();
        }
        result.push_back(std::move(reference));
    }
    return result;
}

Validation validateDefinitionReferences(const cache::Cache& cache,
                                        const DefinitionDraft& draft,
                                        const DefinitionDraft& inherited) {
    const auto original = definitionReferences(inherited);
    const std::unordered_map<std::string, Reference> previous(original.begin(), original.end());
    ReferenceLookup lookup(cache);
    Validation validation;
    for (const auto& [field, reference] : definitionReferences(draft)) {
        const auto retained = previous.find(field);
        if (retained != previous.end() && retained->second == reference) continue;
        if (reference.asset == Asset::Count) {
            validation.errors.push_back({ErrorKind::Target, field + " has invalid appearance slot " + std::to_string(reference.id)});
            continue;
        }
        const std::string target = std::string(Names[static_cast<std::size_t>(reference.asset)]) +
                                   " ID " + std::to_string(reference.id);
        try {
            if (!lookup.contains(reference)) {
                validation.errors.push_back({ErrorKind::Target, field + " references missing " + target});
            }
        } catch (const std::exception& error) {
            validation.errors.push_back({ErrorKind::Target, field + " cannot resolve " + target + ": " + error.what()});
        }
    }
    return validation;
}

}
