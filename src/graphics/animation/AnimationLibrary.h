#pragma once

#include <cstdint>
#include <mutex>
#include <unordered_map>

#include "animation/AnimationBuilder.h"

namespace eld::sequence { class SequenceStore; }

namespace eld::graphics {

class AnimationLibrary {
public:
    AnimationLibrary(const eld::sequence::SequenceStore& sequences, const eld::assets::animation::FrameStore& frames);

    std::shared_ptr<const Animation> get(std::uint16_t sequenceId);
    std::shared_ptr<const Animation> find(std::uint16_t sequenceId);
    bool contains(std::uint16_t sequenceId) const;
    // Drop cached resources explicitly even if the native inputs have not changed.
    void invalidate();

private:
    const eld::sequence::SequenceStore& sequences_;
    const eld::assets::animation::FrameStore& frames_;
    std::mutex mutex_;
    std::uint64_t frameRevision_ = 0;
    struct CachedAnimation {
        std::weak_ptr<const sequence::SequenceDefinition> definition;
        std::weak_ptr<const Animation> animation;
    };
    std::unordered_map<std::uint16_t, CachedAnimation> animations_;
};

}
