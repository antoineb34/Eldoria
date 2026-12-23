#pragma once

#include <chrono>
#include <memory>
#include <span>
#include <string_view>

#include "../../../../diagnostics/Profile.h"
#include "diagnostics/EventStore.h"

namespace eld::forge::diagnostics {

using eld::diagnostics::Stage;
using eld::diagnostics::measure;
using eld::diagnostics::Scope;
using Clock = std::chrono::steady_clock;

enum class Source { Agent, Observer, Unattributed, Standalone, Service };

struct OperationIdentity {
    std::string operation;
    std::string correlation;
};

class Telemetry {
public:
    explicit Telemetry(const std::filesystem::path& directory) noexcept;
    EventStore* store() const noexcept { return store_.get(); }
    OperationIdentity identify() noexcept;

private:
    std::unique_ptr<EventStore> store_;
    std::atomic<std::uint64_t> count_ = 0;
};

class Operation {
public:
    Operation(Telemetry& telemetry, const OperationIdentity& identity, Source source,
              const nlohmann::json& request, Clock::time_point received = Clock::now()) noexcept;
    ~Operation();
    Operation(const Operation&) = delete;
    Operation& operator=(const Operation&) = delete;

    void queue(std::string_view state, std::uint64_t job, std::size_t depth) noexcept;
    void started() noexcept;
    void correlate(std::string_view correlation) noexcept;
    void defer() noexcept { finished_ = true; }
    void transport(const eld::diagnostics::Profile& profile, bool failed) noexcept;
    void result(std::string_view key, const nlohmann::json& value) noexcept;
    void finish(const nlohmann::json& reply, std::size_t attachmentBytes = 0) noexcept;
    void failure(std::string_view category, std::string_view message = {}) noexcept;
    void signal(std::string_view category, std::string_view name) noexcept;
    bool active() const noexcept { return store_ && !event_.is_null(); }

    // Called at existing authorization, revision and lifecycle boundaries.
    static void agent(std::string_view name) noexcept;
    static void draft(const nlohmann::json& target, std::uint64_t revision, std::uint64_t previewRevision) noexcept;
    static void retry() noexcept;
    static void connect(std::string_view name, std::string_view state) noexcept;
    static void count(std::string_view name, std::uint64_t value) noexcept;
    static void parameters(const nlohmann::json& fields) noexcept;
    static void capture(const nlohmann::json& metadata, std::span<const std::uint8_t> pixels) noexcept;
    static void publication(const nlohmann::json& metadata) noexcept;
    static void annotation(const nlohmann::json& fields) noexcept;
    static bool enabled() noexcept { return current_ && current_->active(); }

private:
    void submit(std::string_view kind, std::string_view status, nlohmann::json fields) noexcept;

    EventStore* store_;
    Operation* previous_;
    static thread_local Operation* current_;
    eld::diagnostics::Profile profile_;
    eld::diagnostics::ProfileBinding binding_;
    Clock::time_point received_;
    Clock::time_point started_{};
    nlohmann::json event_;
    bool finished_ = false;
};

nlohmann::json buildInformation();

}
