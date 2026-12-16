#include "animation/SequenceAssembler.h"

#include <stdexcept>
#include <string>
#include <utility>

namespace eld::graphics {

SequenceAssembler::SequenceAssembler(const sequence::SequenceStore& sequences,
                                     const animation::AnimationFrameTable& frames)
    : sequences_(sequences), frames_(frames) {}

sequence::SequenceResource SequenceAssembler::read(std::uint16_t id) const {
    return assemble(id, *sequences_.read(id));
}

std::optional<sequence::SequenceResource> SequenceAssembler::find(std::uint16_t id) const {
    if (const auto definition = sequences_.find(id)) {
        return assemble(id, *definition);
    }
    return std::nullopt;
}

bool SequenceAssembler::contains(std::uint16_t id) const {
    return sequences_.contains(id);
}

sequence::SequenceResource SequenceAssembler::assemble(
    std::uint16_t id, const sequence::SequenceDefinition& definition
) const {
    sequence::SequenceResource resource{.id = id, .data = definition, .resolvedFrames = {}};

    resource.resolvedFrames.reserve(
        resource.data.frames.size()
    );

    for (
        const sequence::SequenceFrameReference& frame :
        resource.data.frames
    ) {
        const auto primary =
            frames_.find(
                frame.primaryFrameId
            );

        if (!primary.has_value()) {
            throw std::runtime_error(
                "Sequence " +
                std::to_string(id) +
                " references missing primary frame " +
                std::to_string(frame.primaryFrameId)
            );
        }

        std::optional<sequence::AnimationFrameHandle> secondary;

        if (frame.secondaryFrameId.has_value()) {
            const auto resolvedSecondary =
                frames_.find(
                    *frame.secondaryFrameId
                );

            if (!resolvedSecondary.has_value()) {
                throw std::runtime_error(
                    "Sequence " +
                    std::to_string(id) +
                    " references missing secondary frame " +
                    std::to_string(
                        *frame.secondaryFrameId
                    )
                );
            }

            secondary.emplace(
                sequence::AnimationFrameHandle{
                    &resolvedSecondary->frame,
                    resolvedSecondary->skeleton
                }
            );
        }

        resource.resolvedFrames.push_back({
            sequence::AnimationFrameHandle{
                &primary->frame,
                primary->skeleton
            },
            secondary
        });
    }

    return resource;
}

}
