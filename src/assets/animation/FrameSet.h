#pragma once

#include <memory>
#include <optional>

#include "animation/Frame.h"
#include "animation/Skeleton.h"

namespace eld::assets::animation {

struct FrameSet {
    Skeleton skeleton;
    std::vector<Frame> frames;
    bool operator==(const FrameSet&) const = default;
};

class FrameReference {
public:
    static FrameReference at(std::shared_ptr<const FrameSet> set, std::size_t index);
    static std::optional<FrameReference> find(std::shared_ptr<const FrameSet> set, std::uint16_t frameId);

    const Frame& frame() const { return owner_->frames[index_]; }
    const Skeleton& skeleton() const { return owner_->skeleton; }

private:
    friend class FrameStore;
    FrameReference(std::shared_ptr<const FrameSet> owner, std::size_t index);

    std::shared_ptr<const FrameSet> owner_;
    std::size_t index_;
};

}
