#pragma once

#include <cstddef>
#include <cstdint>

#include "animation/AnimationData.h"
#include "world/animation/AnimationState.h"

namespace eld::graphics {

struct AnimationSample {
    std::size_t index;
    bool completed;
};

class AnimationPlayer {
public:
    static AnimationSample sample(
        const eld::animation::AnimationData& animation, double elapsedMilliseconds, eld::world::AnimationLoop loop
    );

    static std::size_t frameIndex(const eld::world::AnimationState& state);
    static const eld::animation::Frame* currentFrame(const eld::world::AnimationState& state);

    static bool advance(eld::world::AnimationState& state, std::uint64_t deltaMilliseconds);
    static bool stepForward(eld::world::AnimationState& state);
    static bool stepBackward(eld::world::AnimationState& state);
    static void seek(eld::world::AnimationState& state, std::size_t index);
};

}
