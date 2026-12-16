#pragma once

#include <cstdint>
#include <mutex>
#include <optional>
#include <unordered_map>

#include "animation/AnimationFrameResource.h"
#include "animation/FrameStore.h"

namespace eld::animation {

// Temporary lifetime bridge for the existing SequenceStore/SequenceResource.
class AnimationFrameTable {
public:
    explicit AnimationFrameTable(const eld::assets::animation::FrameStore& frames);

    std::optional<AnimationFrameResource> find(std::uint16_t frameId) const;
    bool contains(std::uint16_t frameId) const;

private:
    const eld::assets::animation::FrameStore& frames_;
    mutable std::mutex mutex_;
    mutable std::unordered_map<std::uint16_t, eld::assets::animation::FrameReference> pinned_;
};

}
