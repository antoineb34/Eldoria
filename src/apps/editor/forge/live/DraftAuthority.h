#pragma once

#include <cstdint>
#include <optional>
#include <set>
#include <string>

#include <nlohmann/json.hpp>

namespace eld::forge::live {

// One monotonic generation accompanies a draft, including changes to its
// reserved regions. The draft revision still guards every actual mutation.
struct DraftAuthority {
    using Json = nlohmann::json;

    std::string owner;
    std::uint64_t generation = 0;
    std::set<std::string> displaced;
    bool reservationsEnabled = false;
    Json reservations = Json::object();

    void checkGeneration(const Json& input, bool local, bool transfer = false) const;
    bool holdsRegion(const std::string& participant) const;
    void requireWholeDraft(const std::string& participant) const;

    // Returns a notification for the displaced participant. Call on a copy
    // until both the requested edit and the authority change can be accepted.
    Json transfer(const std::string& draft, const std::string& actor, const std::string& destination,
                  const std::string& editor, const std::string& coordinator,
                  std::optional<std::uint16_t> region = std::nullopt);

    Json authorizeEdit(const std::string& draft, const std::string& actor, const std::string& editor,
                       bool shared, const std::set<std::uint16_t>& affected);
};

}
