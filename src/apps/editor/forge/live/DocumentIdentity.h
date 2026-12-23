#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "command/CommandSequence.h"

namespace eld::forge::live {

// Compare resolved targets within one workspace. Creation and explicit copies
// have no native destination yet, even when they reference a stored donor.
std::optional<std::string> nativeDocumentKey(const CommandTarget& target);

// Stable across retries and journal replay. Draft names are unique and never
// recycled within a workspace.
std::string documentIdentity(std::string_view profile, std::string_view snapshot,
                             const CommandTarget& target, std::string_view draftName);

}
