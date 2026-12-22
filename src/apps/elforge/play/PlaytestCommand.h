#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <nlohmann/json.hpp>
#include "world/Position.h"

namespace eld::elforge {

// The bridge has authenticated the participant and stripped its envelope.
// All remaining fields are validated before selecting or creating a tab.
struct PlaytestCommand {
    std::string action;
    std::uint64_t tab = 0;
    std::string profile;
    std::optional<world::TilePosition> spawn;
    std::optional<std::uint32_t> nearNpc;
    bool working = false;
    std::uint64_t previewId = 0;
    int radius = 6;
    std::uint32_t since = 0;

    static PlaytestCommand parse(const nlohmann::json& request);
    bool submitsInput() const;
    void authorize(const std::string& participant, const std::string& owner,
                   bool focused, bool healthy) const;
};

nlohmann::json playtestEvents(const nlohmann::json& snapshot, std::uint32_t since);

}
