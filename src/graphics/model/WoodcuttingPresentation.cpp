#include "WoodcuttingPresentation.h"

#include <algorithm>
#include <limits>
#include <utility>

#include "InventoryModel.h"

#include "graphics/animation/AnimationPlayer.h"
#include "graphics/animation/ModelAnimator.h"

namespace eld::graphics {
bool WoodcuttingPresentation::prepare(
    std::uint32_t itemId, std::uint16_t nativeItem, const eld::model::ModelData& body,
    const eld::animation::presentation::AnimationPresentationCatalog& catalog,
    const eld::item::ItemStore& items, const eld::model::ModelStore& assets,
    const eld::sequence::SequenceStore& sequences, ModelLibrary& modelLibrary
) {
    if (animations_.contains(itemId)) {
        return true;
    }
    if (body.vertices.empty()) {
        return false;
    }
    const auto item = items.find(nativeItem);
    if (!item) {
        return false;
    }

    using eld::animation::presentation::AnimationAction;
    const auto profile = catalog.resolveItem(*item);
    const auto binding = std::ranges::find_if(profile.bindings, [](const auto& entry) {
        return entry.action == AnimationAction::Use && entry.variant == "Woodcut";
    });
    if (binding == profile.bindings.end() || !binding->sequenceId) {
        return false;
    }
    return prepareSequence(itemId, *item, *binding->sequenceId, body, assets, sequences, modelLibrary);
}

bool WoodcuttingPresentation::prepareSequence(
    std::uint32_t itemId, const eld::item::ItemData& tool, std::uint16_t sequenceId,
    const eld::model::ModelData& body, const eld::model::ModelStore& assets,
    const eld::sequence::SequenceStore& sequences, ModelLibrary& modelLibrary
) {
    if (animations_.contains(itemId)) {
        return true;
    }
    if (body.vertices.empty()) {
        return false;
    }
    const auto appearance = prepareWornMaleModel(body, tool, assets);
    return appearance && prepareModelSequence(itemId, sequenceId, *appearance, sequences, modelLibrary);
}

bool WoodcuttingPresentation::prepareModelSequence(
    std::uint32_t bindingId, std::uint16_t sequenceId, const eld::model::ModelData& model,
    const eld::sequence::SequenceStore& sequences, ModelLibrary& modelLibrary
) {
    if (animations_.contains(bindingId)) {
        return true;
    }
    const auto definition = sequences.find(sequenceId);
    if (!definition || definition->frames.empty()) {
        return false;
    }

    Animation animation{.frames = {}, .definition = definition};
    animation.frames.reserve(definition->frames.size());
    const ModelAnimator animator;
    for (const auto& entry : definition->frames) {
        const auto& frame = entry.primary;
        const auto animated = animator.apply(model, frame);
        const auto renderModel = modelLibrary.create(animated.mesh);
        const auto& bounds = renderModel->bounds;
        if (!bounds) {
            return false;
        }
        // ElClient's player mesh scale is one tile per 128 native model units.
        animation.frames.push_back({renderModel, -bounds->minimum.y / 128.0f});
    }

    animations_.emplace(bindingId, std::move(animation));
    return true;
}

std::optional<ChopFrame> WoodcuttingPresentation::sample(
    const std::optional<ConfirmedChopPose>& pose, std::uint32_t serverTick,
    std::uint16_t tickMilliseconds, std::uint32_t elapsedIntoTick
) const {
    if (!pose || pose->actionSequence == 0 || tickMilliseconds == 0) {
        return std::nullopt;
    }
    const auto loaded = animations_.find(pose->axeItem);
    if (loaded == animations_.end()) {
        return std::nullopt;
    }

    // Tick age uses unsigned subtraction across wraparound. A future pose stays
    // at its first frame until its start tick arrives.
    const auto ticks = serverTick - pose->startTick;
    std::uint64_t elapsed = 0;
    if (ticks <= std::numeric_limits<std::int32_t>::max()) {
        elapsed = std::uint64_t(ticks) * tickMilliseconds
            + std::min<std::uint32_t>(elapsedIntoTick, tickMilliseconds);
    }

    const auto& animation = loaded->second;
    const auto selected = AnimationPlayer::sample(
        *animation.definition, static_cast<double>(elapsed), eld::world::AnimationLoop::Native);
    const auto& frame = animation.frames[selected.index];
    return ChopFrame{frame.model, frame.groundOffset, pose->facing};
}

}
