#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <vector>

#include "content/animation/AnimationPresentationCatalog.h"
#include "definition/item/ItemStore.h"
#include "model/ModelStore.h"
#include "model/ModelLibrary.h"
#include "animation/SequenceAssembler.h"
#include "world/Position.h"

namespace eld::graphics {

struct ConfirmedChopPose {
    std::uint32_t actionSequence;
    std::uint32_t axeItem;
    std::uint32_t startTick;
    eld::world::FacingDirection facing;
};

struct ChopFrame {
    std::shared_ptr<const eld::render::Model> model;
    float groundOffset;
    eld::world::FacingDirection facing;
};

class WoodcuttingPresentation {
public:
    // Prepare once per axe for the player's base appearance. Clear cached poses when that appearance changes.
    bool prepare(
        std::uint32_t itemId, std::uint16_t nativeItem, const eld::assets::model::Model& body,
        const eld::animation::presentation::AnimationPresentationCatalog& catalog,
        const eld::item::ItemStore& items, const eld::assets::model::ModelStore& assets,
        const eld::graphics::SequenceAssembler& sequences, ModelLibrary& modelLibrary
    );

    bool prepareSequence(
        std::uint32_t itemId, const eld::item::ItemDefinition& tool, std::uint16_t sequenceId,
        const eld::assets::model::Model& body, const eld::assets::model::ModelStore& assets,
        const eld::graphics::SequenceAssembler& sequences, ModelLibrary& modelLibrary
    );

    bool prepareModelSequence(
        std::uint32_t bindingId, std::uint16_t sequenceId, const eld::assets::model::Model& model,
        const eld::graphics::SequenceAssembler& sequences, ModelLibrary& modelLibrary
    );

    std::optional<ChopFrame> sample(
        const std::optional<ConfirmedChopPose>& pose, std::uint32_t serverTick,
        std::uint16_t tickMilliseconds, std::uint32_t elapsedIntoTick = 0
    ) const;

    void clear() { animations_.clear(); }

private:
    struct Frame {
        std::shared_ptr<const eld::render::Model> model;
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
