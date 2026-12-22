#pragma once

#include <array>
#include <stdexcept>
#include <string_view>

#include "command/CommandSequence.h"

namespace eld::forge {

// Family capabilities apply after the self-contained recipe and owner checks.
// Independent map documents support checkpoints; the legacy shared world does not.
struct LiveDraftPolicy {
    std::string_view family;
    bool shared;
    bool document;
    bool (*matches)(const CommandTarget&);
};

template<class Target>
constexpr LiveDraftPolicy draftFamily(std::string_view family, bool shared, bool document) {
    return {family, shared, document, [](const CommandTarget& target) {
        return std::holds_alternative<Target>(target);
    }};
}

inline constexpr std::array LiveDraftPolicies{
    draftFamily<ImageTarget>("image", true, true),
    draftFamily<ModelTarget>("model", true, true),
    draftFamily<DefinitionTarget>("definition", true, true),
    draftFamily<animation::FrameTarget>("frame_set", true, true),
    draftFamily<WorldTarget>("world", true, true)
};
static_assert(LiveDraftPolicies.size() == std::variant_size_v<CommandTarget>);

inline const LiveDraftPolicy& liveDraftPolicy(const CommandTarget& target) {
    for (const auto& policy : LiveDraftPolicies) {
        if (policy.matches(target)) return policy;
    }
    throw std::logic_error("Missing Forge live draft policy");
}

}
