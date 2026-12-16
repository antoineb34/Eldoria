#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "animation/FrameSet.h"
#include "sequence/SequenceData.h"

namespace eld::graphics {

struct AnimationFrame {
    eld::assets::animation::FrameReference primary;
    std::optional<eld::assets::animation::FrameReference> secondary;
    std::uint64_t endMilliseconds;
};

struct Animation {
    eld::sequence::SequenceData definition;
    std::vector<AnimationFrame> frames;

    std::uint64_t frameStart(std::size_t index) const {
        return index == 0 ? 0 : frames.at(index - 1).endMilliseconds;
    }

    std::uint64_t duration() const {
        return frames.empty() ? 0 : frames.back().endMilliseconds;
    }

    std::size_t loopStart() const {
        const auto length = definition.frameStep.value_or(0);
        return length > 0 && length <= frames.size() ? frames.size() - length : 0;
    }
};

}
