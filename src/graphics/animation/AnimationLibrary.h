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
    // Call after replacing the sequence definitions. FrameStore refresh is detected automatically.
    void invalidate();

private:
    const eld::sequence::SequenceStore& sequences_;
    const eld::assets::animation::FrameStore& frames_;
    std::mutex mutex_;
    std::uint64_t frameRevision_ = 0;
    std::unordered_map<std::uint16_t, std::weak_ptr<const Animation>> animations_;
};

}
