#pragma once

#include <memory>
#include <optional>

#include "animation/Animation.h"
#include "sequence/SequenceData.h"

namespace eld::assets::animation { class FrameStore; }

namespace eld::graphics {

class AnimationBuilder {
public:
    static constexpr std::uint32_t ClientCycleMilliseconds = 20;

    std::shared_ptr<const Animation> build(const eld::sequence::SequenceData& definition,
                                            const eld::assets::animation::FrameStore& frames,
                                            std::optional<std::uint16_t> sequenceId = std::nullopt) const;

    // Resolve draft previews without touching the cache.
    std::shared_ptr<const Animation> build(const eld::assets::animation::FrameSet& draft) const;
    std::shared_ptr<const Animation> build(const eld::sequence::SequenceData& definition,
                                            const eld::assets::animation::FrameSet& draft) const;
};

}
