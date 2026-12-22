#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <nlohmann/json.hpp>
#include <vector>

namespace eld::elforge {

// Scope and identifiers are captured from one displayed draft revision.
// A reserved region has its own controller, but shares the draft generation.
struct FollowAuthority {
    std::string key, draft, owner;
    std::uint64_t revision, generation;
    std::optional<std::uint16_t> region;
    std::vector<std::string> recipients;

    static FollowAuthority displayed(const std::string& key, const std::string& name,
        const nlohmann::json& summary, std::optional<std::uint16_t> selectedRegion = {}) {
        FollowAuthority claim{key,name,summary.at("owner").get<std::string>(),
            summary.at("revision").get<std::uint64_t>(),summary.at("generation").get<std::uint64_t>(),{},{}};
        if (selectedRegion && summary.at("reservations_enabled")) {
            const auto& reservations = summary.at("reservations");
            const auto it = reservations.find(std::to_string(*selectedRegion));
            if (it != reservations.end()) {
                claim.region = selectedRegion;
                claim.owner = it->get<std::string>();
            }
        }
        return claim;
    }

    nlohmann::json request(const std::string& session, std::uint64_t change,
                           const std::string& assignee = {}) const {
        nlohmann::json result{{"op","take_over"},{"session",session},{"draft",draft},
            {"revision",revision},{"generation",generation},{"id","editor-take-" + std::to_string(change)}};
        if (region) result["region"] = *region;
        if (!assignee.empty()) result["assignee"] = assignee;
        return result;
    }
};

struct FollowDocument {
    std::string agent;
    std::string draft;
    std::uint64_t generation = 0;
    std::optional<std::uint16_t> region;
    std::uint64_t epoch = 0;
    bool operator==(const FollowDocument&) const = default;
};

// Browsing is sticky, even through reconnects. An explicit resume waits for
// the observation requested after the click before it can move the viewport.
struct FollowSession {
    bool enabled = true;
    std::string preferredAgent;
    std::uint64_t refreshId = 0;
    std::optional<FollowDocument> active;
    std::string key;

    void release() {
        active.reset();
        key.clear();
    }

    void detach() {
        enabled = false;
        release();
    }

    void resume(std::uint64_t ticket) {
        enabled = true;
        refreshId = ticket;
    }

    bool ready(std::uint64_t received) const {
        return enabled && received >= refreshId;
    }
};

inline std::optional<std::uint16_t> followedRegion(
    const std::vector<std::uint16_t>& regions,
    const std::optional<std::array<int,3>>& tile) {
    if (regions.empty()) return std::nullopt;
    if (tile) {
        const auto [x,y,plane] = *tile;
        if (x >= 0 && x < 16384 && y >= 0 && y < 16384 && plane >= 0 && plane < 4) {
            const auto id = static_cast<std::uint16_t>(((x/64) << 8) | (y/64));
            if (std::find(regions.begin(),regions.end(),id) != regions.end()) return id;
        }
    }
    return regions.front();
}

} // namespace eld::elforge
