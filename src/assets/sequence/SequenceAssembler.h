#pragma once

#include "animation/AnimationFrameTable.h"
#include "sequence/SequenceDefinition.h"
#include "sequence/SequenceResource.h"

namespace eld::sequence {

class SequenceAssembler {
public:
    SequenceAssembler() = default;

    explicit SequenceAssembler(
        const eld::animation::AnimationFrameTable& frames
    );

    SequenceResource assemble(
        std::uint16_t id,
        SequenceDefinition data
    ) const;

private:
    const eld::animation::AnimationFrameTable*
        frames_ = nullptr;
};

}
