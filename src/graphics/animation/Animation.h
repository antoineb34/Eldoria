#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "animation/FrameSet.h"

namespace eld::graphics {

class ModelDocument;
namespace model { struct AnimationClip; }

struct AnimationFrame {
    eld::assets::animation::FrameReference primary;
    std::optional<eld::assets::animation::FrameReference> secondary;
    std::uint64_t endMilliseconds;
};

struct Animation {
    struct Clip {
        std::shared_ptr<const ModelDocument> document;
        const model::AnimationClip* source;
        std::vector<double> keyMilliseconds;
    };

    std::optional<std::uint16_t> frameStep;
    std::vector<AnimationFrame> frames;
    std::optional<Clip> clip;

    std::uint64_t frameStart(std::size_t index) const {
        return index == 0 ? 0 : frames.at(index - 1).endMilliseconds;
    }

    std::uint64_t duration() const {
        return frames.empty() ? 0 : frames.back().endMilliseconds;
    }

    double durationMilliseconds() const {
        return clip ? clip->keyMilliseconds.back() : static_cast<double>(duration());
    }

    std::size_t loopStart() const {
        const auto length = frameStep.value_or(0);
        return length > 0 && length <= frames.size() ? frames.size() - length : 0;
    }
};

}
