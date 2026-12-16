#pragma once

#include "animation/AnimationFrameTable.h"
#include "animation/SequenceResource.h"
#include "definition/sequence/SequenceStore.h"

namespace eld::graphics {

class SequenceAssembler {
public:
    SequenceAssembler(const sequence::SequenceStore& sequences,
                      const animation::AnimationFrameTable& frames);

    sequence::SequenceResource read(std::uint16_t id) const;
    std::optional<sequence::SequenceResource> find(std::uint16_t id) const;
    bool contains(std::uint16_t id) const;

private:
    sequence::SequenceResource assemble(std::uint16_t id, const sequence::SequenceDefinition& definition) const;

    const sequence::SequenceStore& sequences_;
    const animation::AnimationFrameTable& frames_;
};

}
