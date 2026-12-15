#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include "content/animation/AnimationPresentationCatalog.h"
#include "item/ItemLoader.h"
#include "model/ModelLoader.h"
#include "model/ModelSystem.h"
#include "sequence/SequenceLoader.h"
#include "world/Position.h"

namespace eld::graphics {

struct ConfirmedChopPose {
    std::uint32_t actionSequence;
    std::uint32_t axeItem;
    std::uint32_t startTick;
    eld::world::FacingDirection facing;
};

struct ChopFrame {
    eld::render::ModelHandle model;
    float groundOffset;
    eld::world::FacingDirection facing;
};

class WoodcuttingPresentation {
public:
    explicit WoodcuttingPresentation(eld::render::ModelManager& models) : models_(models) {}

    // Prepare once per axe for the player's base appearance. Clear cached poses when that appearance changes.
    bool prepare(
        std::uint32_t itemId, std::uint16_t nativeItem, const eld::model::ModelData& body,
        const eld::animation::presentation::AnimationPresentationCatalog& catalog,
        const eld::item::ItemLoader& items, const eld::model::ModelLoader& assets,
        const eld::sequence::SequenceLoader& sequences, ModelSystem& modelSystem
    );

    bool prepareSequence(
        std::uint32_t itemId, const eld::item::ItemData& tool, std::uint16_t sequenceId,
        const eld::model::ModelData& body, const eld::model::ModelLoader& assets,
        const eld::sequence::SequenceLoader& sequences, ModelSystem& modelSystem
    );

    bool prepareModelSequence(
        std::uint32_t bindingId, std::uint16_t sequenceId, const eld::model::ModelData& model,
        const eld::sequence::SequenceLoader& sequences, ModelSystem& modelSystem
    );

    std::optional<ChopFrame> sample(
        const std::optional<ConfirmedChopPose>& pose, std::uint32_t serverTick,
        std::uint16_t tickMilliseconds, std::uint32_t elapsedIntoTick = 0
    ) const;

    void clear() { animations_.clear(); }

private:
    struct Frame {
        eld::render::ModelHandle model;
        float groundOffset;
        std::uint64_t endMilliseconds;
    };

    struct Animation {
        eld::render::OwnedModels owner;
        std::vector<Frame> frames;
        std::uint64_t loopStartMilliseconds = 0;
    };

    eld::render::ModelManager& models_;
    std::map<std::uint32_t, Animation> animations_;
};

}
