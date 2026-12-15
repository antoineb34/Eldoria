#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "animation/FrameData.h"
#include "sequence/SequenceData.h"

namespace eld::animation {

inline constexpr std::uint32_t ClientCycleMilliseconds = 20;

struct AnimationFrame {
    Frame primary;
    std::optional<Frame> secondary;
    std::uint64_t endMilliseconds;
};

struct AnimationData {
    eld::sequence::SequenceData data;
    std::vector<AnimationFrame> frames;

    std::uint64_t frameStart(std::size_t index) const {
        return index == 0 ? 0 : frames[index - 1].endMilliseconds;
    }

    std::uint64_t duration() const {
        return frames.empty() ? 0 : frames.back().endMilliseconds;
    }

    std::size_t loopStart() const {
        const auto step = data.frameStep.value_or(0);
        return step > 0 && step <= frames.size() ? frames.size() - step : 0;
    }
};

}
