#include "diagnostics/Telemetry.h"

#include <algorithm>
#include <cctype>
#include <sys/resource.h>

#include "capture/SceneCapture.h"
#include "diagnostics/BuildInfo.h"
#include "diagnostics/Privacy.h"

namespace eld::forge::diagnostics {
namespace {
using Json = nlohmann::json;

std::string_view sourceName(Source source) {
    switch (source) {
        case Source::Agent: return "agent";
        case Source::Observer: return "observer";
        case Source::Unattributed: return "unattributed";
        case Source::Standalone: return "standalone";
        case Source::Service: return "service";
    }
    return "service";
}

std::int64_t elapsed(Clock::time_point begin, Clock::time_point end = Clock::now()) noexcept {
    return std::chrono::duration_cast<std::chrono::microseconds>(end - begin).count();
}

Json stages(const eld::diagnostics::Profile& profile) {
    Json result = Json::object();
    for (std::size_t i = 0; i < profile.stages.size(); ++i) {
        const auto& measurement = profile.stages[i];
        if (!measurement.count) continue;
        result[eld::diagnostics::StageNames[i]] = {
            {"count",measurement.count},{"total_us",measurement.totalUs},{"max_us",measurement.maxUs},
            {"bytes",measurement.bytes}
        };
    }
    return result;
}

}

Json buildInformation() {
    return {{"project","Eldoria"},{"version",BuildVersion},{"git_branch",BuildGitBranch},{"git_commit",BuildGitCommit},
            {"compiler",BuildCompiler},{"platform",BuildSystem},{"build_type",BuildType}};
}

Telemetry::Telemetry(const std::filesystem::path& directory) noexcept {
    if (directory.empty() || diagnosticsDisabled()) return;
    try {
        store_ = std::make_unique<EventStore>(directory);
    } catch (...) {
        // Diagnostics has no authority to stop authoring.
    }
}

OperationIdentity Telemetry::identify() noexcept {
    if (!store_) return {};
    try {
        const auto operation = store_->producer() + "-" + std::to_string(++count_);
        return {operation, operation};
    } catch (...) {
        return {};
    }
}

thread_local Operation* Operation::current_ = nullptr;

Operation::Operation(Telemetry& telemetry, const OperationIdentity& identity, Source source,
    const Json& request, Clock::time_point received) noexcept
    : store_(identity.operation.empty() ? nullptr : telemetry.store()), previous_(current_),
      binding_(store_ ? &profile_ : nullptr), received_(received) {
    current_ = this;
    if (!store_) return;
    try {
        event_ = requestFields(request);
        event_["format"] = EventFormat;
        event_["version"] = EventVersion;
        event_["session"] = store_->session();
        event_["producer"] = store_->producer();
        event_["operation_id"] = identity.operation;
        event_["correlation_id"] = identity.correlation;
        event_["source"] = sourceName(source);
    } catch (...) {
        event_ = nullptr;
    }
}

Operation::~Operation() {
    if (!finished_) failure("interrupted");
    current_ = previous_;
}

void Operation::submit(std::string_view kind, std::string_view status, Json fields) noexcept {
    if (!active()) return;
    try {
        auto event = event_;
        event.update(fields);
        if (kind == "transport") {
            event.erase("parameters");
            event.erase("commands");
            event.erase("command_count");
            event.erase("command_details_truncated");
            event.erase("result");
        }
        event["kind"] = kind;
        event["status"] = status;
        event["timestamp_ms"] = timestampMs();
        store_->submit(std::move(event));
    } catch (...) {}
}

void Operation::queue(std::string_view state, std::uint64_t job, std::size_t depth) noexcept {
    if (!active()) return;
    try {
        event_["job"] = job;
        if (state == "running") started();
        submit("queue", state, {{"queue_depth",depth},{"queue_wait_us",elapsed(received_)}});
    } catch (...) {}
}

void Operation::correlate(std::string_view correlation) noexcept {
    if (!active() || correlation.empty()) return;
    try {
        event_["correlation_id"] = correlation;
    } catch (...) {}
}

void Operation::started() noexcept {
    if (active() && started_ == Clock::time_point{}) started_ = Clock::now();
}

void Operation::transport(const eld::diagnostics::Profile& profile, bool failed) noexcept {
    if (!active()) return;
    try {
        submit("transport", failed ? "error" : "ok", {{"category","socket"},{"stages",stages(profile)}});
    } catch (...) {}
}

void Operation::result(std::string_view key, const Json& value) noexcept {
    if (!active()) return;
    try {
        event_["result"][key] = value;
    } catch (...) {}
}

void Operation::finish(const Json& reply, std::size_t attachmentBytes) noexcept {
    if (!active() || finished_) return;
    finished_ = true;
    try {
        const auto start = started_ == Clock::time_point{} ? received_ : started_;
        auto result = resultFields(reply);
        if (event_.contains("result")) result.update(event_["result"]);
        if (attachmentBytes) result["attachment_bytes"] = attachmentBytes;
        const auto duration = elapsed(start);
        const auto workspaceWait = result.value("workspace_wait_us",std::int64_t{0});
        Json fields{{"duration_us",duration},{"execution_us",std::max<std::int64_t>(0,duration-workspaceWait)},
            {"queue_wait_us",elapsed(received_, start)},{"stages",stages(profile_)},{"result",std::move(result)}};
        if (profile_.renderCacheHits || profile_.renderCacheMisses) {
            fields["region_geometry_cache"] = {{"hits",profile_.renderCacheHits},{"misses",profile_.renderCacheMisses}};
        }
        // Process peak, including other active operations. Sample the system
        // only on expensive operations and lifecycle events.
        if (fields.at("duration_us").get<std::int64_t>() >= 10000 || event_["source"] == "service") {
            rusage usage{};
            if (::getrusage(RUSAGE_SELF, &usage) == 0) fields["process_peak_rss_kib"] = usage.ru_maxrss;
        }
        const auto valid = fields["result"].value("valid",true);
        const bool ok = reply.value("ok",false) && valid;
        if (!ok) {
            const auto category = errorCategory(valid ? reply.value("category","operation") : "validation");
            fields["error"] = {{"category",category},{"message",errorMessage(category,reply.value("message",""))}};
        }
        submit("operation", ok ? "ok" : "error", std::move(fields));
    } catch (...) {}
}

void Operation::failure(std::string_view category, std::string_view message) noexcept {
    if (!active() || finished_) return;
    try {
        finish({{"ok",false},{"category",category},{"message",message}});
    } catch (...) {}
}

void Operation::signal(std::string_view category, std::string_view name) noexcept {
    if (!active()) return;
    try {
        submit("lifecycle", name, {{"category",category},{"result",Json::object()}});
    } catch (...) {}
}

void Operation::agent(std::string_view name) noexcept {
    if (!enabled()) return;
    try {
        current_->event_["agent"] = label(name);
        if (current_->event_["source"] == "unattributed") current_->event_["source"] = "agent";
    } catch (...) {}
}

void Operation::draft(const Json& target, std::uint64_t revision, std::uint64_t previewRevision) noexcept {
    if (!enabled()) return;
    try {
        current_->event_["draft_target"] = domainFields(target);
        current_->event_["draft_revision"] = revision;
        current_->event_["preview_revision"] = previewRevision;
    } catch (...) {}
}

void Operation::retry() noexcept {
    if (!enabled()) return;
    try {
        current_->event_["retry"] = true;
    } catch (...) {}
}

void Operation::connect(std::string_view name, std::string_view state) noexcept {
    if (!enabled()) return;
    try {
        current_->submit("lifecycle", state, {{"category","connection"},{"agent",label(name)},
                                             {"result",Json::object()}});
    } catch (...) {}
}

void Operation::count(std::string_view name, std::uint64_t value) noexcept {
    if (enabled()) current_->result(name, value);
}

void Operation::parameters(const Json& fields) noexcept {
    if (!enabled()) return;
    try {
        current_->event_["parameters"] = domainFields(fields);
    } catch (...) {}
}

void Operation::capture(const Json& metadata, std::span<const std::uint8_t> pixels) noexcept {
    if (!enabled()) return;
    try {
        current_->result("capture",domainFields(metadata));
        current_->result("color_sha256",contentFingerprint({reinterpret_cast<const char*>(pixels.data()),pixels.size()}));
    } catch (...) {}
}

void Operation::publication(const Json& metadata) noexcept {
    if (!enabled()) return;
    try {
        const auto fields = resultFields(metadata);
        if (fields.contains("assets")) current_->result("assets",fields["assets"]);
        for (const auto key : {"source_snapshot","candidate_snapshot","published_snapshot"}) {
            const auto digest = metadata.value(key,"");
            if (digest.size() == 64 && std::ranges::all_of(digest,[](unsigned char ch) { return std::isxdigit(ch); })) {
                current_->result(key,digest);
            }
        }
    } catch (...) {}
}

void Operation::annotation(const Json& fields) noexcept {
    if (enabled()) current_->result("annotation", fields);
}

}
