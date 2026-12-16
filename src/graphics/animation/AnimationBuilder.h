#pragma once

#include <memory>

#include "animation/Animation.h"

namespace eld::assets::animation { class FrameStore; }

namespace eld::graphics {

class AnimationBuilder {
public:
    static constexpr std::uint32_t ClientCycleMilliseconds = 20;

    std::shared_ptr<const Animation> build(const eld::sequence::SequenceData& definition,
                                            const eld::assets::animation::FrameStore& frames) const;

    // Resolve a preview entirely from an editable draft without touching the cache.
    std::shared_ptr<const Animation> build(const eld::sequence::SequenceData& definition,
                                            const eld::assets::animation::FrameSet& draft) const;
};

}
