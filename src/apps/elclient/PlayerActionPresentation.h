#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <vector>

#include "apps/content/animation/AnimationPresentationCatalog.h"
#include "definition/item/ItemStore.h"
#include "model/ModelStore.h"
#include "model/ModelLibrary.h"
#include "animation/AnimationLibrary.h"
#include "world/Position.h"

namespace eld::client {

struct ConfirmedActionPose {
    std::uint32_t actionSequence;
    std::uint32_t bindingId;
    std::uint32_t startTick;
    eld::world::FacingDirection facing;
};

struct PlayerActionFrame {
    std::shared_ptr<const eld::render::RenderModel> model;
    float groundOffset;
    eld::world::FacingDirection facing;
};

class PlayerActionPresentation {
public:
    // Prepare once per axe for the player's base appearance. Clear cached poses when that appearance changes.
    bool prepareWoodcutting(
        std::uint32_t itemId, std::uint16_t nativeItem, const eld::assets::model::Model& body,
        const eld::animation::presentation::AnimationPresentationCatalog& catalog,
        const eld::item::ItemStore& items, const eld::assets::model::ModelStore& assets,
        graphics::AnimationLibrary& animations, graphics::ModelLibrary& modelLibrary
    );

    bool prepareWornSequence(
        std::uint32_t itemId, const eld::item::ItemDefinition& tool, std::uint16_t sequenceId,
        const eld::assets::model::Model& body, const eld::assets::model::ModelStore& assets,
        graphics::AnimationLibrary& animations, graphics::ModelLibrary& modelLibrary
    );

    bool prepareModelSequence(
        std::uint32_t bindingId, std::uint16_t sequenceId, const eld::assets::model::Model& model,
        graphics::AnimationLibrary& animations, graphics::ModelLibrary& modelLibrary
    );

    std::optional<PlayerActionFrame> sample(
        const std::optional<ConfirmedActionPose>& pose, std::uint32_t serverTick,
        std::uint16_t tickMilliseconds, std::uint32_t elapsedIntoTick = 0
    ) const;

    void clear() { animations_.clear(); }

private:
    struct Frame {
        std::shared_ptr<const eld::render::RenderModel> model;
        float groundOffset;
        std::uint64_t endMilliseconds;
    };

    struct Animation {
        std::vector<Frame> frames;
        std::uint64_t loopStartMilliseconds = 0;
    };

    std::map<std::uint32_t, Animation> animations_;
};

}
