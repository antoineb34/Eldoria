#pragma once

#include <memory>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace eld::forge::live {

// Published recipes are immutable. History and sealed documents can share
// prefixes even after a compensating commit drops steps from the current head.
using ProjectSteps = std::vector<std::shared_ptr<const nlohmann::json>>;

nlohmann::json committedPlan(const ProjectSteps& steps);
nlohmann::json compactStatus(const nlohmann::json& status, const nlohmann::json& request);
nlohmann::json describeMembers(const nlohmann::json& members);
std::vector<nlohmann::json> orderMembers(const nlohmann::json& members);
bool isProjectCommit(const nlohmann::json& op);

struct ProjectHistory {
    ProjectSteps steps;
    nlohmann::json entries = nlohmann::json::array();
    std::vector<std::size_t> active;
    std::string snapshot;
    // Bytes in the canonical release plan, including its envelope and group IDs.
    std::size_t planBytes = committedPlan({}).dump().size();

    nlohmann::json lastGroup() const;

    const nlohmann::json& latest() const { return entries.at(active.back()); }
    void append(const std::string& agent, const nlohmann::json& names, std::size_t first);
    void compensate(const std::string& agent);
};

}
