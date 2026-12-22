#include "animation/AnimationBuilder.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

#include "animation/FrameEncoder.h"
#include "animation/FrameStore.h"
#include "model/document/ModelDocument.h"

namespace eld::graphics {
namespace {

std::uint32_t frameDuration(std::uint16_t explicitCycles, std::uint8_t delay) {
    const auto cycles = explicitCycles ? explicitCycles : delay;
    return (cycles ? cycles : 1u) * AnimationBuilder::ClientCycleMilliseconds;
}

std::shared_ptr<const Animation> resolveAnimation(const eld::sequence::SequenceDefinition& definition,
                                                  std::optional<std::uint16_t> sequenceId, const auto& findFrame) {
    Animation animation{.frameStep = definition.frameStep, .frames = {}};
    animation.frames.reserve(definition.frames.size());
    const auto resolve = [&](std::uint16_t id, const char* role) {
        auto frame = findFrame(id);
        if (!frame) {
            const auto source = sequenceId ? "Sequence " + std::to_string(*sequenceId) : "Animation";
            throw std::runtime_error(source + " references missing " + role + " frame " + std::to_string(id));
        }
        return std::move(*frame);
    };
    std::uint64_t end = 0;
    for (const auto& entry : definition.frames) {
        auto primary = resolve(entry.primaryFrameId, "primary");
        std::optional<eld::assets::animation::FrameReference> secondary;
        if (entry.secondaryFrameId) {
            secondary = resolve(*entry.secondaryFrameId, "secondary");
        }
        end += frameDuration(entry.duration, primary.frame().delay);
        animation.frames.push_back({std::move(primary), std::move(secondary), end});
    }
    return std::make_shared<const Animation>(std::move(animation));
}

}

std::shared_ptr<const Animation> AnimationBuilder::build(
    const eld::sequence::SequenceDefinition& definition, const eld::assets::animation::FrameStore& frames,
    std::optional<std::uint16_t> sequenceId) const {
    return resolveAnimation(definition, sequenceId, [&frames](auto id) { return frames.findFrame(id); });
}

std::shared_ptr<const Animation> AnimationBuilder::build(const eld::assets::animation::FrameSet& draft) const {
    eld::assets::animation::FrameEncoder{}.encode(draft);
    const auto snapshot = std::make_shared<const eld::assets::animation::FrameSet>(draft);
    Animation animation;
    animation.frames.reserve(snapshot->frames.size());
    std::uint64_t end = 0;
    for (std::size_t index = 0; index < snapshot->frames.size(); ++index) {
        const auto primary = eld::assets::animation::FrameReference::at(snapshot, index);
        end += frameDuration(0, primary.frame().delay);
        animation.frames.push_back({primary, std::nullopt, end});
    }
    return std::make_shared<const Animation>(std::move(animation));
}

std::shared_ptr<const Animation> AnimationBuilder::build(
    const eld::sequence::SequenceDefinition& definition, const eld::assets::animation::FrameSet& draft) const {
    eld::assets::animation::FrameEncoder{}.encode(draft);
    const auto snapshot = std::make_shared<const eld::assets::animation::FrameSet>(draft);
    return resolveAnimation(definition, std::nullopt, [&snapshot](auto id) {
        return eld::assets::animation::FrameReference::find(snapshot, id);
    });
}

std::shared_ptr<const Animation> AnimationBuilder::build(
    const eld::sequence::SequenceDefinition& definition, const eld::assets::animation::FrameSet& draft,
    const eld::assets::animation::FrameStore& fallback) const {
    eld::assets::animation::FrameEncoder{}.encode(draft);
    const auto snapshot = std::make_shared<const eld::assets::animation::FrameSet>(draft);
    return resolveAnimation(definition, std::nullopt, [&](auto id) {
        auto ref = eld::assets::animation::FrameReference::find(snapshot, id);
        return ref ? ref : fallback.findFrame(id);
    });
}

std::shared_ptr<const Animation> AnimationBuilder::build(
    std::shared_ptr<const ModelDocument> document, model::Id clipId) const {
    if (!document) {
        throw std::invalid_argument("Animation requires a model document");
    }
    document->validate();
    const auto clip = std::ranges::find(document->animations, clipId, &model::AnimationClip::id);
    if (clip == document->animations.end()) {
        throw std::invalid_argument("Model document has no animation clip " + std::to_string(clipId));
    }

    std::set<std::pair<model::Id, model::TrackProperty>> targets;
    std::vector<double> timeline{0};
    if (clip->duration) {
        const auto milliseconds = *clip->duration * 1000;
        if (!std::isfinite(milliseconds)) {
            throw std::invalid_argument("Animation duration exceeds the playback range");
        }
        timeline.push_back(milliseconds);
    }
    for (const auto& track : clip->tracks) {
        const auto node = std::ranges::find(document->nodes, track.node, &model::Node::id);
        if (!targets.emplace(track.node, track.property).second ||
            (node->transform.affine && !track.keys.empty())) {
            throw std::invalid_argument("Animation track repeats a property or targets an affine-only node");
        }
        if (track.property < model::TrackProperty::Translation || track.property > model::TrackProperty::Scale ||
            track.interpolation < model::Interpolation::Step || track.interpolation > model::Interpolation::Cubic) {
            throw std::invalid_argument("Animation track has an unsupported property or interpolation");
        }
        for (const auto& key : track.keys) {
            if (track.property == model::TrackProperty::Rotation) {
                const auto [x, y, z, w] = key.value;
                if (std::abs(x*x + y*y + z*z + w*w - 1) > 0.0001f) {
                    throw std::invalid_argument("Animation rotation key must contain a unit quaternion");
                }
            }
            const auto milliseconds = key.time * 1000;
            if (!std::isfinite(milliseconds)) {
                throw std::invalid_argument("Animation key time exceeds the playback range");
            }
            timeline.push_back(milliseconds);
        }
    }
    std::ranges::sort(timeline);
    const auto duplicates = std::ranges::unique(timeline);
    timeline.erase(duplicates.begin(), duplicates.end());
    const auto* source = &*clip;
    return std::make_shared<const Animation>(Animation{
        .clip = Animation::Clip{std::move(document), source, std::move(timeline)}
    });
}

}
