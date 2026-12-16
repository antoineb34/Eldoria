#include "diagnostics/Analysis.h"

#include <algorithm>
#include <map>
#include <ranges>
#include <set>
#include <sstream>
#include <tuple>

namespace eld::forge::diagnostics {
namespace {
using Json = nlohmann::json;

struct Timing {
    std::uint64_t count = 0, total = 0, max = 0, bytes = 0;
    void add(std::uint64_t value, std::uint64_t amount = 1, std::uint64_t maximum = 0, std::uint64_t size = 0) {
        count += amount;
        total += value;
        max = std::max(max, amount == 1 ? value : maximum);
        bytes += size;
    }
    Json document() const { return {{"count",count},{"total_us",total},{"max_us",max},
        {"mean_us",count ? total / count : 0},{"bytes",bytes}}; }
};

struct Agent {
    std::uint64_t operations = 0, failed = 0, commands = 0, failedCommands = 0, authoring = 0;
    std::uint64_t queries = 0, captures = 0, retries = 0, conflicts = 0;
    std::uint64_t singles = 0, maxSingles = 0;
    std::string previousDraft;
    Timing execution, queue, workspace;
    Json lastAnnotation;
};

void finding(Json& output, const char* code, std::string_view agent, std::string_view target,
             std::uint64_t measured, std::uint64_t threshold, const char* unit, Json evidence = Json::object()) {
    if (!threshold || measured < threshold || output.size() >= 300) return;
    output.push_back({{"code",code},{"agent",agent},{"target",target},{"measured",measured},
                      {"threshold",threshold},{"unit",unit},{"evidence",std::move(evidence)}});
}

void references(const Json& entry, std::set<std::string>& found) {
    if (entry.is_object() && entry.contains("ref") && entry["ref"].is_string()) {
        found.insert(entry["ref"].get<std::string>());
    }
    if (entry.is_structured()) {
        for (const auto& child : entry) references(child, found);
    }
}

const Json& object(const Json& value, std::string_view name) {
    static const auto empty = Json::object();
    if (auto field = value.find(name); field != value.end() && field->is_object()) return *field;
    return empty;
}

std::string signature(const Json& event) {
    return object(event, "parameters").dump();
}

const char* description(std::string_view code) {
    if (code == "repeated-query") return "Read-only requests with the same recorded parameters and revision";
    if (code == "repeated-capture") return "Agent captures with the same recorded camera and preview revision";
    if (code == "equivalent-drafts") return "Opened drafts with equivalent recorded target settings";
    if (code == "single-command-run") return "Consecutive single-command mutations on one draft";
    if (code == "frequent-failures") return "Commands submitted in failed authoring transactions";
    if (code == "retries") return "Requests returning a previously accepted result";
    if (code == "revision-conflicts") return "Authoring requests rejected for a stale revision";
    if (code == "repeated-edits") return "Successful edits with the same recorded command signature on one draft";
    if (code == "low-visual-coverage") return "Construction commands with few recorded captures or picks";
    if (code == "long-operation") return "Individual operation execution duration";
    if (code == "dependency-blocker") return "Elapsed time between an agent-reported dependency blocker and resolution";
    if (code == "unused-delivery") return "Delivered draft without observed use through a symbolic reference";
    return "Diagnostic finding";
}

using ThresholdMember = std::uint64_t Thresholds::*;
constexpr std::pair<std::string_view, ThresholdMember> Settings[] = {
    {"repeated_queries",&Thresholds::repeatedQueries},{"failed_commands",&Thresholds::failedCommands},
    {"retries",&Thresholds::retries},{"equivalent_drafts",&Thresholds::equivalentDrafts},
    {"consecutive_single_commands",&Thresholds::consecutiveSingleCommands},{"repeated_captures",&Thresholds::repeatedCaptures},
    {"expensive_us",&Thresholds::expensiveUs},{"dependency_wait_us",&Thresholds::dependencyWaitUs},
    {"conflicts",&Thresholds::conflicts},{"repeated_edits",&Thresholds::repeatedEdits},
    {"construction_per_inspection",&Thresholds::constructionPerInspection}
};

}

Thresholds Thresholds::read(const Json& overrides) {
    if (!overrides.is_object()) throw std::invalid_argument("Expected an object of diagnostic thresholds");
    Thresholds result;
    for (const auto& [key, value] : overrides.items()) {
        const auto setting = std::ranges::find(Settings, key, [](const auto& entry) { return entry.first; });
        if (setting == std::end(Settings) || !value.is_number_unsigned()) {
            throw std::invalid_argument("Invalid diagnostic threshold: " + key);
        }
        result.*(setting->second) = value.get<std::uint64_t>();
    }
    return result;
}

Json Thresholds::document() const {
    Json result = Json::object();
    for (const auto& [key, member] : Settings) result[key] = this->*member;
    return result;
}

std::vector<Json> filterEvents(const Snapshot& snapshot, const Filter& filter) {
    std::vector<Json> result;
    std::map<std::string, std::string, std::less<>> agentByOperation;
    if (!filter.agent.empty()) {
        for (const auto& event : snapshot.events) {
            if (event.contains("agent") && event["agent"].is_string()) {
                agentByOperation[event.at("operation_id").get<std::string>()] = event["agent"].get<std::string>();
            }
        }
    }
    for (const auto& event : snapshot.events) {
        const auto timestamp = event.at("timestamp_ms").get<std::int64_t>();
        if ((filter.sinceMs && timestamp < *filter.sinceMs) || (filter.untilMs && timestamp > *filter.untilMs)) continue;
        const auto matches = [&](const char* key, const std::string& wanted) {
            return wanted.empty() || (event.contains(key) && event[key] == wanted);
        };
        if (!matches("session",filter.session) || !matches("target",filter.target) ||
            !matches("category",filter.category) || !matches("status",filter.status)) continue;
        if (!matches("source",filter.source)) continue;
        if (!filter.operation.empty() && !matches("operation_id",filter.operation) &&
            !matches("operation",filter.operation) && !matches("command",filter.operation) &&
            !matches("correlation_id",filter.operation) &&
            (!event.contains("commands") || std::ranges::find(event["commands"], Json(filter.operation)) == event["commands"].end())) continue;
        if (!matches("agent",filter.agent)) {
            const auto found = agentByOperation.find(event.at("operation_id").get_ref<const std::string&>());
            if (found == agentByOperation.end() || found->second != filter.agent) continue;
        }
        result.push_back(event);
    }
    return result;
}

Json analyze(const std::vector<Json>& events, const Thresholds& thresholds) {
    using Pattern = std::tuple<std::string, std::string, std::string, std::uint64_t>;
    std::map<Pattern, std::uint64_t> queries, captures, edits;
    std::map<std::pair<std::string, std::string>, std::set<std::string>> drafts;
    std::map<std::string, Agent, std::less<>> agents;
    std::map<std::string, Timing> stageTimes, operationTimes;
    std::map<std::string, std::uint64_t> commands, rejected, errors, sources;
    std::map<std::string, Json> latestDrafts, latestPresence;
    std::map<std::string, std::string> delivered;
    std::map<std::pair<std::string, std::string>, std::int64_t> blockers;
    std::set<std::string> used, outstanding;
    std::uint64_t peakRss = 0, hits = 0, misses = 0, operations = 0, failures = 0;
    Json findings = Json::array(), builds = Json::array(), context = Json::array();
    for (const auto& event : events) {
        const auto kind = event.value("kind","");
        const auto status = event.value("status","");
        const auto name = event.value("agent","");
        const auto target = event.value("target","");
        const auto source = event.value("source","");
        const auto category = event.value("category","");
        const auto id = event.value("operation_id","");
        const auto timestamp = event.value("timestamp_ms", std::int64_t{});
        const auto& result = object(event, "result");
        peakRss = std::max(peakRss, event.value("process_peak_rss_kib", std::uint64_t{}));
        hits += object(event,"region_geometry_cache").value("hits",std::uint64_t{});
        misses += object(event,"region_geometry_cache").value("misses",std::uint64_t{});
        for (const auto& [stage, sample] : object(event, "stages").items()) {
            if (!sample.is_object()) continue;
            stageTimes[stage].add(sample.value("total_us",std::uint64_t{}), sample.value("count",std::uint64_t{}),
                sample.value("max_us",std::uint64_t{}), sample.value("bytes",std::uint64_t{}));
        }
        if (kind == "queue" && status == "queued") outstanding.insert(id);
        if (kind == "lifecycle" && category == "connection" && !name.empty()) {
            latestPresence[name] = {{"status", status},{"timestamp_ms",timestamp}};
        }
        if (status == "error") {
            ++errors[object(event,"error").value("category",kind == "transport" ? "socket" : "operation")];
            if (kind == "operation") ++failures;
        }
        if (kind != "operation") continue;
        ++operations;
        ++sources[source];
        outstanding.erase(id);
        const auto duration = event.value("execution_us",event.value("duration_us",std::uint64_t{}));
        const auto queue = event.value("queue_wait_us",std::uint64_t{});
        const auto workspace = result.value("workspace_wait_us",std::uint64_t{});
        operationTimes[category].add(duration);
        if (result.contains("build") && std::ranges::find(builds,result["build"]) == builds.end()) builds.push_back(result["build"]);
        if (result.contains("source_snapshot") && category == "service") {
            context.push_back({{"timestamp_ms",timestamp},{"source_snapshot",result["source_snapshot"]},
                               {"project_configured",result.value("project_configured",false)}});
        }
        if (!target.empty() && status == "ok" && (category == "draft" || category == "authoring" || category == "delivery") &&
            result.contains("revision") && !event.value("retry",false)) {
            latestDrafts[target] = {{"agent",name},{"revision",result["revision"]},{"operation",category},
                                   {"target",object(event,"draft_target")}};
        }
        finding(findings,"long-operation",name,target,duration,thresholds.expensiveUs,"microseconds",
                {{"operation_id",id},{"category",category},{"queue_wait_us",queue},{"workspace_wait_us",workspace}});
        const bool namedAgent = !name.empty() && (source == "agent" || source == "standalone");
        if (status == "ok" && !event.value("retry",false) && (category == "draft" || category == "authoring")) {
            references(object(event,"parameters"), used);
        }
        if (status == "ok" && category == "delivery" && !target.empty() && !event.value("retry",false)) {
            delivered[target] = name;
        }
        const auto size = event.value("command_count",std::uint64_t{});
        if (category == "authoring" && !event.value("retry",false) && event.contains("commands") && event["commands"].is_array()) {
            auto& counts = status == "ok" ? commands : rejected;
            for (const auto& command : event["commands"]) if (command.is_string()) ++counts[command.get<std::string>()];
        }
        if (!namedAgent || category == "socket" || category == "connection") continue;
        auto& agent = agents[name];
        ++agent.operations;
        agent.execution.add(duration);
        agent.queue.add(queue);
        agent.workspace.add(workspace);
        if (status == "error") {
            ++agent.failed;
            if (category == "authoring") agent.failedCommands += size;
            if (result.contains("actual_revision") && object(event,"error").value("category","") == "conflict") ++agent.conflicts;
        }
        if (event.value("retry",false)) {
            ++agent.retries;
            continue;
        }
        if (category == "annotation" && result.contains("annotation") && result["annotation"].is_object()) {
            const auto& annotation = result["annotation"];
            agent.lastAnnotation = annotation;
            const auto code = annotation.value("code","");
            const auto subject = annotation.value("target","");
            if (annotation.value("kind","") == "blocker") {
                const auto key = std::pair{name, subject};
                if (code.starts_with("waiting-for-")) blockers.try_emplace(key,timestamp);
                if (code == "resolved") {
                    if (const auto found = blockers.find(key); found != blockers.end()) {
                        const auto us = static_cast<std::uint64_t>(std::max<std::int64_t>(0,timestamp-found->second)) * 1000;
                        finding(findings,"dependency-blocker",name,subject,us,thresholds.dependencyWaitUs,"microseconds",
                                {{"reported",true},{"started_ms",found->second},{"resolved_ms",timestamp}});
                        blockers.erase(found);
                    }
                }
            }
        }
        if (status != "ok" || category != "authoring" || size != 1 || target != agent.previousDraft) agent.singles = 0;
        agent.previousDraft = target;
        if (status != "ok") continue;
        if (category == "inspection" || category == "capture") {
            if (category == "inspection") ++agent.queries;
            else ++agent.captures;
            const auto revision = event.value(category == "capture" ? "preview_revision" : "draft_revision",std::uint64_t{});
            auto& patterns = category == "inspection" ? queries : captures;
            ++patterns[{name,target,event.value("command","") + " " + signature(event),revision}];
        }
        if (category == "draft") drafts[{name,signature(event)}].insert(target);
        if (category == "authoring") {
            ++agent.authoring;
            agent.commands += size;
            if (size == 1) agent.maxSingles = std::max(agent.maxSingles, ++agent.singles);
            if (size && !event.value("command_details_truncated",false)) {
                ++edits[{name,target,signature(event),0}];
            }
        }
    }
    Json agentStats = Json::object();
    std::uint64_t attributedCommands = 0;
    for (const auto& [name, agent] : agents) attributedCommands += agent.commands;
    for (const auto& [name, agent] : agents) {
        finding(findings,"frequent-failures",name,"",agent.failedCommands,thresholds.failedCommands,"commands");
        finding(findings,"retries",name,"",agent.retries,thresholds.retries,"requests");
        finding(findings,"revision-conflicts",name,"",agent.conflicts,thresholds.conflicts,"requests");
        finding(findings,"single-command-run",name,"",agent.maxSingles,thresholds.consecutiveSingleCommands,"transactions");
        finding(findings,"low-visual-coverage",name,"",agent.commands / std::max<std::uint64_t>(1,agent.captures),
            thresholds.constructionPerInspection,"commands per observed capture or pick",
            {{"commands",agent.commands},{"captures_and_picks",agent.captures}});
        agentStats[name] = {{"operations",agent.operations},{"failed_operations",agent.failed},
            {"failure_rate",static_cast<double>(agent.failed) / std::max<std::uint64_t>(1,agent.operations)},
            {"commands",agent.commands},{"command_share",static_cast<double>(agent.commands) /
                std::max<std::uint64_t>(1,attributedCommands)},{"failed_commands",agent.failedCommands},
            {"authoring_operations",agent.authoring},
            {"inspections",agent.queries},{"captures_and_picks",agent.captures},{"retries",agent.retries},
            {"revision_conflicts",agent.conflicts},{"execution",agent.execution.document()},
            {"queue_wait",agent.queue.document()},{"workspace_wait",agent.workspace.document()},
            {"last_reported_annotation",agent.lastAnnotation}};
    }
    const auto reportPatterns = [&](const auto& patterns, const char* code, std::uint64_t threshold, const char* unit) {
        for (const auto& [key, count] : patterns) {
            const auto& [agent,target,recorded,revision] = key;
            finding(findings,code,agent,target,count,threshold,unit,{{"signature",recorded},{"revision",revision}});
        }
    };
    reportPatterns(queries,"repeated-query",thresholds.repeatedQueries,"requests");
    reportPatterns(captures,"repeated-capture",thresholds.repeatedCaptures,"requests");
    reportPatterns(edits,"repeated-edits",thresholds.repeatedEdits,"transactions");
    for (const auto& [key, names] : drafts) {
        finding(findings,"equivalent-drafts",key.first,"",names.size(),thresholds.equivalentDrafts,"drafts",{{"drafts",names}});
    }
    for (const auto& [draft, name] : delivered) {
        if (!used.contains(draft)) finding(findings,"unused-delivery",name,draft,1,1,"delivered draft",
                                          {{"scope","symbolic references in the selected events"}});
    }
    Json performance{{"stages",Json::object()},{"operations",Json::object()},{"process_peak_rss_kib",peakRss},
                     {"region_geometry_cache",{{"hits",hits},{"misses",misses}}}};
    for (const auto& [name, timing] : stageTimes) performance["stages"][name] = timing.document();
    for (const auto& [name, timing] : operationTimes) performance["operations"][name] = timing.document();
    return {{"format","eldoria.forge.diagnostic-report"},{"version",1},
            {"event_count",events.size()},{"operations",operations},{"failed_operations",failures},{"by_source",sources},
            {"first_event_ms",events.empty() ? Json(nullptr) : events.front().at("timestamp_ms")},
            {"last_event_ms",events.empty() ? Json(nullptr) : events.back().at("timestamp_ms")},
            {"incomplete_operations",outstanding},{"agents",agentStats},{"drafts",latestDrafts},{"presence",latestPresence},
            {"commands",commands},{"rejected_commands",rejected},{"errors",errors},{"performance",performance},
            {"builds",builds},{"project_context",context},{"findings",findings},{"thresholds",thresholds.document()}};
}

std::string renderReport(const Json& report) {
    std::ostringstream out;
    out << "# Forge diagnostics\n\n" << report.at("event_count") << " events, " << report.at("operations") <<
        " completed operations, " << report.at("failed_operations") << " failed operations.\n\n";
    out << "Sources " << report.at("by_source").dump() << "\n";
    out << "Event window (UTC epoch ms) " << report.at("first_event_ms") << " to " << report.at("last_event_ms") << "\n";
    out << "Queued operations without a retained result " << report.at("incomplete_operations").size() << "\n";
    for (const auto& build : report.at("builds")) {
        out << "Build " << build.value("git_branch","") << " at " << build.value("git_commit","")
            << " (" << build.value("build_type","") << ", " << build.value("compiler","") << ")\n";
    }
    out << "\n## Agents\n\n";
    for (const auto& [name, row] : report.at("agents").items()) {
        out << "- " << name << " | " << row.at("commands") << " accepted commands | "
            << row.at("failed_operations") << " failed operations | " << row.at("inspections") << " inspections | "
            << row.at("captures_and_picks") << " captures and picks | " << row.at("queue_wait").at("total_us") << " µs queued\n";
    }
    out << "\n## Commands and errors\n\n";
    for (const auto& [name, count] : report.at("commands").items()) out << "- " << name << " | " << count << " accepted\n";
    for (const auto& [name, count] : report.at("rejected_commands").items()) out << "- " << name << " | " << count << " in failed transactions\n";
    for (const auto& [name, count] : report.at("errors").items()) out << "- " << name << " | " << count << " errors\n";
    out << "\n## Performance\n\n";
    for (const auto& [name, timing] : report.at("performance").at("stages").items()) {
        out << "- " << name << " | " << timing.at("count") << " samples | " << timing.at("total_us")
            << " µs total | " << timing.at("max_us") << " µs maximum\n";
    }
    out << "\n## Heuristic findings\n\n";
    for (const auto& row : report.at("findings")) {
        out << "- " << description(row.at("code").get<std::string>()) << " | "
            << row.at("agent").get<std::string>() << " " << row.at("target").get<std::string>() << " | "
            << row.at("measured") << " " << row.at("unit").get<std::string>() << " (threshold " << row.at("threshold") << ")\n";
    }
    out << "\nFindings apply to retained, selected events. Timings include nested stages and can overlap. "
           "Time between requests is unobserved. Dependency blockers are agent-reported. Symbolic reference coverage "
           "depends on retained commands and parameter limits. Automated observer work is excluded from agent statistics.\n";
    return out.str();
}

}
