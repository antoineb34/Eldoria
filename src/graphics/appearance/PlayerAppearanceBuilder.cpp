#include "appearance/PlayerAppearanceBuilder.h"

#include <span>

#include "appearance/ModelAssembly.h"

namespace eld::graphics {
namespace {

void applyRecolors(assets::model::Model& model, const identity_kit::IdentityKitDefinition& kit) {
    for (auto& face : model.faces) {
        for (std::size_t i = 0; i < kit.recolorSources.size(); ++i) {
            if (kit.recolorSources[i] && kit.recolorDestinations[i] && face.color == *kit.recolorSources[i]) {
                face.color = *kit.recolorDestinations[i];
                break;
            }
        }
    }
}

void appendKit(std::optional<assets::model::Model>& result, std::span<const std::uint16_t> ids,
               const identity_kit::IdentityKitDefinition& kit, const assets::model::ModelStore& models) {
    for (const auto id : ids) {
        if (const auto source = models.find(id)) {
            auto part = *source;
            applyRecolors(part, kit);
            if (!result) result.emplace();
            appendModelPart(*result, part);
        }
    }
}

}

std::shared_ptr<const identity_kit::IdentityKitDefinition> PlayerAppearanceBuilder::defaultKit(
    std::uint8_t bodyPartId, const identity_kit::IdentityKitStore& kits) const {
    for (const auto id : kits.listIds()) {
        auto kit = kits.read(id);
        if (kit->selectable && kit->bodyPartId == bodyPartId && !kit->modelIds.empty()) {
            return kit;
        }
    }
    return {};
}

std::optional<assets::model::Model> PlayerAppearanceBuilder::buildKit(
    const identity_kit::IdentityKitDefinition& kit, const assets::model::ModelStore& models) const {
    auto ids = kit.modelIds;
    if (ids.empty()) {
        for (const auto id : kit.headModelIds) {
            if (id) ids.push_back(*id);
        }
    }

    std::optional<assets::model::Model> result;
    appendKit(result, ids, kit, models);
    return result;
}

std::optional<assets::model::Model> PlayerAppearanceBuilder::buildDefault(
    const identity_kit::IdentityKitStore& kits, const assets::model::ModelStore& models,
    AppearanceGender gender, const std::array<bool, 7>& hiddenParts) const {
    std::optional<assets::model::Model> result;
    const int firstPart = gender == AppearanceGender::Male ? 0 : 7;

    // Head, jaw, torso, arms, hands, legs, and feet in native order.
    for (std::size_t part = 0; part < hiddenParts.size(); ++part) {
        if (hiddenParts[part]) continue;
        const auto kit = defaultKit(static_cast<std::uint8_t>(firstPart + part), kits);
        if (kit) appendKit(result, kit->modelIds, *kit, models);
    }
    return result;
}

}
