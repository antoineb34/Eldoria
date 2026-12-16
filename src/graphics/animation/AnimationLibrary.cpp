#include "animation/AnimationLibrary.h"

#include "animation/FrameStore.h"
#include "sequence/SequenceStore.h"

namespace eld::graphics {

AnimationLibrary::AnimationLibrary(const eld::sequence::SequenceStore& sequences,
                                   const eld::assets::animation::FrameStore& frames)
    : sequences_(sequences), frames_(frames) {}

std::shared_ptr<const Animation> AnimationLibrary::get(std::uint16_t sequenceId) {
    const std::lock_guard lock(mutex_);
    for (;;) {
        const auto revision = frames_.revision();
        if (frameRevision_ != revision) {
            frameRevision_ = revision;
            animations_.clear();
        }
        if (const auto existing = animations_.find(sequenceId); existing != animations_.end()) {
            if (auto animation = existing->second.lock()) {
                return animation;
            }
        }
        auto animation = AnimationBuilder{}.build(sequences_.data(sequenceId), frames_, sequenceId);
        if (frames_.revision() == revision) {
            animations_.insert_or_assign(sequenceId, animation);
            return animation;
        }
    }
}

std::shared_ptr<const Animation> AnimationLibrary::find(std::uint16_t sequenceId) {
    return contains(sequenceId) ? get(sequenceId) : nullptr;
}

bool AnimationLibrary::contains(std::uint16_t sequenceId) const {
    return sequences_.contains(sequenceId);
}

void AnimationLibrary::invalidate() {
    const std::lock_guard lock(mutex_);
    animations_.clear();
}

}
