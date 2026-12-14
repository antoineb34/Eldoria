#include "WoodcuttingPresentation.h"

#include <algorithm>
#include <limits>
#include <utility>

#include "InventoryModel.h"

#include "render/animation/AnimationPlayer.h"
#include "render/animation/ModelAnimator.h"

namespace eld::graphics {
namespace {

void appendWornModel(
    eld::model::ModelData& player, const eld::model::ModelData& worn, std::int8_t maleYOffset
) {
    const auto vertexStart = static_cast<std::uint32_t>(player.vertices.size());
    const auto mappingStart = static_cast<std::uint32_t>(player.textureMappings.size());

    // Worn items are authored in player-model space. Preserve their native skin
    // labels so the tool and hands are transformed in the same skeleton.
    for (auto vertex : worn.vertices) {
        vertex.y += maleYOffset;
        player.vertices.push_back(vertex);
    }
    for (auto mapping : worn.textureMappings) {
        mapping.originVertex += vertexStart;
        mapping.uVertex += vertexStart;
        mapping.vVertex += vertexStart;
        player.textureMappings.push_back(mapping);
    }
    for (auto face : worn.faces) {
        face.a += vertexStart;
        face.b += vertexStart;
        face.c += vertexStart;
        if (face.textureMappingIndex) {
            *face.textureMappingIndex += mappingStart;
        }
        player.faces.push_back(face);
    }
}

}

bool WoodcuttingPresentation::prepare(
    std::uint32_t itemId, std::uint16_t nativeItem, const eld::model::ModelData& body,
    const eld::animation::presentation::AnimationPresentationCatalog& catalog,
    const eld::item::ItemLoader& items, const eld::model::ModelLoader& assets,
    const eld::sequence::SequenceLoader& sequences, ModelSystem& modelSystem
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
    const auto sequence = sequences.find(*binding->sequenceId);
    if (!sequence || sequence->resolvedFrames.empty() || sequence->resolvedFrames.size() != sequence->data.frames.size()) {
        return false;
    }

    auto appearance = body;
    bool attached = false;
    for (const auto id : item->maleModelIds) {
        if (!id) {
            continue;
        }
        const auto* worn = assets.find(*id);
        if (!worn) {
            return false;
        }
        auto wornAppearance = *worn;
        applyItemRecolors(wornAppearance, *item);
        appendWornModel(appearance, wornAppearance, item->maleModelOffset);
        attached = true;
    }
    if (!attached) {
        return false;
    }

    Animation animation{eld::render::OwnedModels(models_), {}, 0};
    animation.frames.reserve(sequence->resolvedFrames.size());
    eld::render::AnimationPlayer timeline;
    timeline.setSequence(*sequence);
    const eld::render::ModelAnimator animator;
    std::uint64_t clock = 0;
    for (const auto& entry : sequence->resolvedFrames) {
        const auto frame = entry.primary.resource();
        const auto animated = animator.apply(appearance, frame.frame, frame.skeleton);
        const auto model = modelSystem.create(animated.mesh, animation.owner);
        const auto& bounds = models_.get(model).bounds;
        if (!bounds) {
            return false;
        }
        clock += timeline.currentFrameDurationMilliseconds();
        // ElClient's player mesh scale is one tile per 128 native model units.
        animation.frames.push_back({model, -bounds->minimum.y / 128.0f, clock});
        timeline.stepForward();
    }

    if (sequence->data.frameStep && *sequence->data.frameStep > 0 &&
        *sequence->data.frameStep < animation.frames.size()) {
        const auto preceding = animation.frames.size() - *sequence->data.frameStep - 1;
        animation.loopStartMilliseconds = animation.frames[preceding].endMilliseconds;
    }
    animations_.emplace(itemId, std::move(animation));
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
    const auto end = animation.frames.back().endMilliseconds;
    if (elapsed >= end) {
        const auto loopStart = animation.loopStartMilliseconds;
        elapsed = loopStart + (elapsed - loopStart) % (end - loopStart);
    }
    const auto frame = std::ranges::upper_bound(animation.frames, elapsed, {}, &Frame::endMilliseconds);
    return ChopFrame{frame->model, frame->groundOffset, pose->facing};
}

}
