#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>

#include "animation/AnimationFrameResource.h"

namespace eld::animation {

class AnimationStore;


class AnimationFrameTable {
public:
    explicit AnimationFrameTable(
        const AnimationStore& animations
    );

    std::optional<AnimationFrameResource> find(
        std::uint16_t frameId
    ) const;

    bool contains(
        std::uint16_t frameId
    ) const;

private:
    struct FrameLocation {
        std::uint16_t animationId = 0;
        std::size_t frameIndex = 0;
    };

    void build() const;

    const AnimationStore* animations_;

    mutable std::map<
        std::uint16_t,
        FrameLocation
    > frames_;

    mutable bool built_ = false;
};

}
