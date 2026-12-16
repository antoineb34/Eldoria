#include "animation/AnimationFrameTable.h"

#include <utility>

namespace eld::animation {

AnimationFrameTable::AnimationFrameTable(const eld::assets::animation::FrameStore& frames) : frames_(frames) {}

std::optional<AnimationFrameResource> AnimationFrameTable::find(std::uint16_t frameId) const {
    const std::lock_guard lock(mutex_);
    if (const auto existing = pinned_.find(frameId); existing != pinned_.end()) {
        return AnimationFrameResource{existing->second.frame(), existing->second.skeleton().slots};
    }
    auto frame = frames_.findFrame(frameId);
    if (!frame) {
        return std::nullopt;
    }
    const auto found = pinned_.emplace(frameId, std::move(*frame)).first;
    return AnimationFrameResource{found->second.frame(), found->second.skeleton().slots};
}

bool AnimationFrameTable::contains(std::uint16_t frameId) const {
    return find(frameId).has_value();
}

}
