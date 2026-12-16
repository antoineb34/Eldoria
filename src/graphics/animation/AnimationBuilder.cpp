#include "animation/AnimationBuilder.h"

#include <stdexcept>
#include <string>
#include <utility>

#include "animation/FrameEncoder.h"
#include "animation/FrameStore.h"

namespace eld::graphics {
namespace {

std::shared_ptr<const Animation> resolveAnimation(const eld::sequence::SequenceData& definition, const auto& findFrame) {
    Animation animation{.definition = definition, .frames = {}};
    animation.frames.reserve(definition.frames.size());
    const auto resolve = [&](std::uint16_t id, const char* role) {
        auto frame = findFrame(id);
        if (!frame) {
            throw std::runtime_error("Sequence " + std::to_string(definition.id) + " references missing " +
                                     role + " frame " + std::to_string(id));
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
        const auto units = entry.duration ? entry.duration : primary.frame().delay;
        end += (units ? units : 1u) * AnimationBuilder::ClientCycleMilliseconds;
        animation.frames.push_back({std::move(primary), std::move(secondary), end});
    }
    return std::make_shared<const Animation>(std::move(animation));
}

}

std::shared_ptr<const Animation> AnimationBuilder::build(
    const eld::sequence::SequenceData& definition, const eld::assets::animation::FrameStore& frames) const {
    return resolveAnimation(definition, [&frames](auto id) { return frames.findFrame(id); });
}

std::shared_ptr<const Animation> AnimationBuilder::build(
    const eld::sequence::SequenceData& definition, const eld::assets::animation::FrameSet& draft) const {
    eld::assets::animation::FrameEncoder{}.encode(draft);
    const auto snapshot = std::make_shared<const eld::assets::animation::FrameSet>(draft);
    return resolveAnimation(definition, [&snapshot](auto id) {
        return eld::assets::animation::FrameReference::find(snapshot, id);
    });
}

}
