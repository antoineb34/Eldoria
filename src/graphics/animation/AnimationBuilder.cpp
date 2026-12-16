#include "animation/AnimationBuilder.h"

#include <stdexcept>
#include <string>
#include <utility>

#include "animation/FrameEncoder.h"
#include "animation/FrameStore.h"

namespace eld::graphics {
namespace {

std::uint32_t frameDuration(std::uint16_t explicitCycles, std::uint8_t delay) {
    const auto cycles = explicitCycles ? explicitCycles : delay;
    return (cycles ? cycles : 1u) * AnimationBuilder::ClientCycleMilliseconds;
}

std::shared_ptr<const Animation> resolveAnimation(const eld::sequence::SequenceData& definition,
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
    const eld::sequence::SequenceData& definition, const eld::assets::animation::FrameStore& frames,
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
    const eld::sequence::SequenceData& definition, const eld::assets::animation::FrameSet& draft) const {
    eld::assets::animation::FrameEncoder{}.encode(draft);
    const auto snapshot = std::make_shared<const eld::assets::animation::FrameSet>(draft);
    return resolveAnimation(definition, std::nullopt, [&snapshot](auto id) {
        return eld::assets::animation::FrameReference::find(snapshot, id);
    });
}

}
