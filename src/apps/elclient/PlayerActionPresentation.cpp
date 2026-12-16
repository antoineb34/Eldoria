#include "PlayerActionPresentation.h"

#include <algorithm>
#include <limits>
#include <utility>

#include "appearance/ItemAppearanceBuilder.h"

#include "graphics/animation/AnimationPlayer.h"
#include "graphics/animation/ModelAnimator.h"

namespace eld::client {
bool PlayerActionPresentation::prepareWoodcutting(
    std::uint32_t itemId, std::uint16_t nativeItem, const eld::assets::model::Model& body,
    const eld::animation::presentation::AnimationPresentationCatalog& catalog,
    const eld::item::ItemStore& items, const eld::assets::model::ModelStore& assets,
    graphics::AnimationLibrary& animations, graphics::ModelLibrary& modelLibrary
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
    const auto profile = catalog.resolveItem(nativeItem, *item);
    const auto binding = std::ranges::find_if(profile.bindings, [](const auto& entry) {
        return entry.action == AnimationAction::Use && entry.variant == "Woodcut";
    });
    if (binding == profile.bindings.end() || !binding->sequenceId) {
        return false;
    }
    return prepareWornSequence(itemId, *item, *binding->sequenceId, body, assets, animations, modelLibrary);
}

bool PlayerActionPresentation::prepareWornSequence(
    std::uint32_t itemId, const eld::item::ItemDefinition& tool, std::uint16_t sequenceId,
    const eld::assets::model::Model& body, const eld::assets::model::ModelStore& assets,
    graphics::AnimationLibrary& animations, graphics::ModelLibrary& modelLibrary
) {
    if (animations_.contains(itemId)) {
        return true;
    }
    if (body.vertices.empty()) {
        return false;
    }
    const auto appearance = graphics::ItemAppearanceBuilder{}.attachWornMale(body, tool, assets);
    return appearance && prepareModelSequence(itemId, sequenceId, *appearance, animations, modelLibrary);
}

bool PlayerActionPresentation::prepareModelSequence(
    std::uint32_t bindingId, std::uint16_t sequenceId, const eld::assets::model::Model& model,
    graphics::AnimationLibrary& animations, graphics::ModelLibrary& modelLibrary
) {
    if (animations_.contains(bindingId)) {
        return true;
    }
    const auto sequence = animations.find(sequenceId);
    if (!sequence || sequence->frames.empty()) {
        return false;
    }

    Animation animation;
    animation.frames.reserve(sequence->frames.size());
    eld::graphics::AnimationPlayer timeline;
    timeline.setAnimation(sequence);
    const eld::graphics::ModelAnimator animator;
    std::uint64_t clock = 0;
    for (const auto& entry : sequence->frames) {
        const auto frame = entry.primary;
        const auto animated = animator.apply(model, frame.frame(), frame.skeleton().slots);
        const auto renderModel = modelLibrary.create(animated.mesh);
        const auto& bounds = renderModel->bounds;
        if (!bounds) {
            return false;
        }
        clock += timeline.currentFrameDurationMilliseconds();
        // ElClient's player mesh scale is one tile per 128 native model units.
        animation.frames.push_back({renderModel, -bounds->minimum.y / 128.0f, clock});
        timeline.stepForward();
    }

    animation.loopStartMilliseconds = sequence->frameStart(sequence->loopStart());
    animations_.emplace(bindingId, std::move(animation));
    return true;
}

std::optional<PlayerActionFrame> PlayerActionPresentation::sample(
    const std::optional<ConfirmedActionPose>& pose, std::uint32_t serverTick,
    std::uint16_t tickMilliseconds, std::uint32_t elapsedIntoTick
) const {
    if (!pose || pose->actionSequence == 0 || tickMilliseconds == 0) {
        return std::nullopt;
    }
    const auto loaded = animations_.find(pose->bindingId);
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
    const auto end = animation.frames.back().endMilliseconds;
    if (elapsed >= end) {
        const auto loopStart = animation.loopStartMilliseconds;
        elapsed = loopStart + (elapsed - loopStart) % (end - loopStart);
    }
    const auto frame = std::ranges::upper_bound(animation.frames, elapsed, {}, &Frame::endMilliseconds);
    return PlayerActionFrame{frame->model, frame->groundOffset, pose->facing};
}

}
