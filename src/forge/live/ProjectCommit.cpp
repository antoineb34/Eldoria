#include "live/ProjectCommit.h"

#include <algorithm>
#include <map>
#include <set>

#include "session/Validation.h"

namespace eld::forge::live {
namespace {
using Json = nlohmann::json;
void references(const Json& value, std::set<std::string>& names) {
    if (value.is_object() && value.contains("ref")) {
        names.insert(value.at("ref").get<std::string>());
    } else if (value.is_structured()) {
        for (const auto& field : value) references(field, names);
    }
}
}

bool isProjectCommit(const Json& op) {
    return op == "deliver" || op == "commit_set" || op == "compensate";
}

Json committedPlan(const ProjectSteps& steps) {
    auto records = Json::array();
    for (const auto& step : steps) records.push_back(*step);
    return {{"format","eldoria.forge.publication"},{"version",2},{"steps",std::move(records)}};
}

Json compactStatus(const Json& status, const Json& request) {
    Json result = Json::object();
    for (const auto* field : {"ok", "version", "change", "profile", "source_snapshot", "project",
            "project_revision", "commit_revision", "committed_snapshot", "publication",
            "linked_previews", "active_documents", "max_active_documents", "local_editor", "world_builder", "world",
            "agents", "handoff_requests", "ready_for_release", "can_compensate", "compensation_target",
            "compensation_owner"})
        result[field] = status.at(field);
    result["compact"] = true;
    const auto& drafts = status.at("drafts");
    auto& selected = result["drafts"] = Json::object();
    if (request.contains("draft")) {
        const auto name = request.at("draft").get<std::string>();
        if (!drafts.contains(name))
            throw ForgeError(ErrorKind::Target, "Forge draft is absent: " + name);
        selected[name] = drafts.at(name);
    } else {
        for (const auto& [name, draft] : drafts.items()) {
            if (draft.at("delivered")) continue;
            auto& summary = selected[name];
            for (const auto* field : {"owner", "target", "revision", "generation", "shared", "document_id",
                    "independent_world", "document_dirty", "document_saved", "delivered", "reservations", "reservations_enabled",
                    "can_undo", "can_redo", "preview_revision"})
                if (draft.contains(field)) summary[field] = draft.at(field);
        }
    }
    return result;
}

// Compact review of the staged inputs without echoing imported file data,
// pixel buffers or command bodies. Revisions describe the current candidate.
Json describeMembers(const Json& members) {
    auto result = Json::array();
    for (const auto& member : members) {
        std::set<std::string> names;
        if (member.contains("commands")) references(member.at("commands"),names);
        result.push_back({{"draft",member.at("draft")},{"revision",member.at("revision")},
            {"generation",member.at("generation")},{"references",names},
            {"extra_commands",member.contains("commands") ? member.at("commands").size() : 0}});
    }
    return result;
}

// Kahn's algorithm with request order as the tie-breaker. Committed names
// and type/ordinal checks are resolved by PublicationPlan against cold data.
std::vector<Json> orderMembers(const Json& members) {
    if (!members.is_array() || members.empty() || members.size() > 32)
        throw ForgeError(ErrorKind::Recipe, "A commit requires 1 to 32 draft revisions");
    std::map<std::string,std::set<std::string>> pending;
    for (const auto& member : members) {
        const auto name = member.at("draft").get<std::string>();
        auto [it, inserted] = pending.try_emplace(name);
        if (!inserted) throw ForgeError(ErrorKind::Recipe, "Duplicate draft in commit");
        for (const auto& [key, value] : member.items()) {
            if (key != "draft" && key != "revision" && key != "generation" && key != "options" && key != "commands")
                throw ForgeError(ErrorKind::Recipe, "Unknown commit member property " + key);
        }
        if (member.contains("commands")) {
            if (!member.at("commands").is_array())
                throw ForgeError(ErrorKind::Recipe, "Expected an array of commands");
            references(member.at("commands"), it->second);
        }
    }
    std::vector<Json> result;
    while (!pending.empty()) {
        const auto ready = std::ranges::find_if(members, [&](const auto& member) {
            const auto found = pending.find(member.at("draft").template get<std::string>());
            return found != pending.end() && std::ranges::none_of(found->second,
                [&](const auto& ref) { return pending.contains(ref); });
        });
        if (ready == members.end()) throw ForgeError(ErrorKind::Recipe, "Cyclic draft references in commit");
        pending.erase(ready->at("draft").get<std::string>());
        result.push_back(*ready);
    }
    return result;
}

Json ProjectHistory::lastGroup() const {
    const auto first = latest().at("first_step").get<std::size_t>();
    auto group = committedPlan({});
    for (std::size_t i = first; i < steps.size(); ++i) {
        auto step = *steps[i];
        // A standalone suffix starts at 1. Keep original IDs for release and undo.
        step["commit"] = 1;
        group["steps"].push_back(std::move(step));
    }
    return group;
}

void ProjectHistory::append(const std::string& agent, const Json& names, std::size_t first) {
    for (auto i = first; i < steps.size(); ++i)
        planBytes += steps[i]->dump().size() + (i != 0);
    active.push_back(entries.size());
    entries.push_back({{"commit_revision",entries.size()+1}, {"agent",agent}, {"kind","commit"},
        {"drafts",names}, {"first_step",first}});
}

void ProjectHistory::compensate(const std::string& agent) {
    if (active.empty()) throw ForgeError(ErrorKind::Conflict, "No active project commit to compensate");
    const auto& last = latest();
    if (last.at("agent") != agent)
        throw ForgeError(ErrorKind::Conflict, "Only the author can compensate this commit");
    const auto first = last.at("first_step").get<std::size_t>();
    for (auto i = first; i < steps.size(); ++i)
        planBytes -= steps[i]->dump().size() + (i != 0);
    steps.resize(first);
    entries.push_back({{"commit_revision",entries.size()+1}, {"agent",agent}, {"kind","compensate"},
        {"drafts",last.at("drafts")}, {"compensates",last.at("commit_revision")}});
    active.pop_back();
}

}
