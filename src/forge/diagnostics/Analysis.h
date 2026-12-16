#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "diagnostics/EventStore.h"

namespace eld::forge::diagnostics {

struct Filter {
    std::string session, agent, operation, target, category, source, status;
    std::optional<std::int64_t> sinceMs, untilMs;
};

struct Thresholds {
    std::uint64_t repeatedQueries = 4;
    std::uint64_t failedCommands = 3;
    std::uint64_t retries = 2;
    std::uint64_t equivalentDrafts = 2;
    std::uint64_t consecutiveSingleCommands = 5;
    std::uint64_t repeatedCaptures = 3;
    std::uint64_t expensiveUs = 250000;
    std::uint64_t dependencyWaitUs = 100000;
    std::uint64_t conflicts = 2;
    std::uint64_t repeatedEdits = 3;
    std::uint64_t constructionPerInspection = 10;

    static Thresholds read(const nlohmann::json& overrides);
    nlohmann::json document() const;
};

std::vector<nlohmann::json> filterEvents(const Snapshot& snapshot, const Filter& filter);
nlohmann::json analyze(const std::vector<nlohmann::json>& events, const Thresholds& thresholds = {});
std::string renderReport(const nlohmann::json& report);

}
