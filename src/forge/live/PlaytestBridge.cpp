#include "live/PlaytestBridge.h"

#include "session/Validation.h"

#include <algorithm>
#include <cctype>
#include <exception>
#include <optional>
#include <utility>

namespace eld::forge::live {
namespace {
using Clock = std::chrono::steady_clock;
using Json = nlohmann::json;
constexpr std::size_t MaxPending = 8;
constexpr std::size_t MaxReceipts = 128;
constexpr std::size_t MaxBytes = 4096;

void validate(const Json& input) {
    if (!input.is_object() || input.size() > 32 || input.contains("agent"))
        throw ForgeError(ErrorKind::Recipe, "Expected a flat playtest request without an agent override");
    for (const auto& [key, value] : input.items()) {
        if (key.size() > 64 || value.is_structured() ||
            (value.is_string() && value.get_ref<const std::string&>().size() > MaxBytes))
            throw ForgeError(ErrorKind::Recipe, "Playtest accepts small scalar arguments only");
    }
    if (input.dump().size() > MaxBytes)
        throw ForgeError(ErrorKind::Recipe, "Playtest requests must fit in 4096 bytes");
    const auto action = input.at("action").get<std::string>();
    if (action == "inspect" || action == "events" || action == "capture" || action == "list") {
        if (input.contains("id"))
            throw ForgeError(ErrorKind::Recipe, "Read-only playtest requests do not use a request ID");
        return;
    }
    const auto id = input.value("id", "");
    if (id.empty() || id.size() > 64 || !std::ranges::all_of(id, [](unsigned char c) {
            return std::isalnum(c) || c == '.' || c == '-' || c == '_';
        }))
        throw ForgeError(ErrorKind::Recipe, "Playtest commands require a valid request ID");
}
}

struct PlaytestBridge::Job {
    std::string agent, id;
    Json body;
    Clock::time_point startBy;
    std::optional<LiveReply> result;
    std::exception_ptr failure;
};

PlaytestBridge::PlaytestBridge(std::chrono::milliseconds queueLimit, std::chrono::milliseconds runLimit)
    : queueLimit_(queueLimit), runLimit_(runLimit) {}

void PlaytestBridge::setHandler(LiveServiceHost::PlaytestHandler handler) {
    std::lock_guard lock(mutex_);
    if (!handler || handler_ || stopped_) throw std::logic_error("Invalid playtest handler registration");
    handler_ = std::move(handler);
}

LiveReply PlaytestBridge::request(const std::string& authenticatedAgent, const Json& input) {
    validate(input);
    auto body = input;
    for (const auto* key : {"op", "session", "client", "id"}) body.erase(key);
    const auto id = input.value("id", "");
    std::unique_lock lock(mutex_);
    if (!handler_) throw ForgeError(ErrorKind::Target, "Playtest requires a running ElForge authoring host");
    if (stopped_) throw ForgeError(ErrorKind::Conflict, "Playtest host is stopping");

    // Coalesce simultaneous retries and replay recent mutation receipts.
    // Readbacks always come from the live tab and never cache PNG attachments.
    Entry job;
    if (!id.empty()) {
        const auto matches = [&](const Entry& item) { return item->agent == authenticatedAgent && item->id == id; };
        if (running_ && matches(running_)) job = running_;
        else if (const auto it = std::ranges::find_if(pending_, matches); it != pending_.end()) job = *it;
        else if (const auto it = std::ranges::find_if(completed_, matches); it != completed_.end()) job = *it;
        if (job && job->body.dump() != body.dump())
            throw ForgeError(ErrorKind::Conflict, "Request ID was used for a different playtest command");
    }
    if (!job) {
        if (pending_.size() >= MaxPending) throw ForgeError(ErrorKind::Conflict, "Playtest queue is full");
        job = std::make_shared<Job>(Job{authenticatedAgent, id, std::move(body), Clock::now() + queueLimit_, {}, {}});
        pending_.push_back(job);
    }

    while (!job->result && !job->failure && !stopped_) {
        const auto running = running_ == job;
        const auto deadline = running ? job->startBy + runLimit_ : job->startBy;
        if (Clock::now() >= deadline) {
            if (running) {
                // The editor may be loading a cache. The command has already
                // started, so do not tell a caller that it was cancelled.
                return {{{"ok",false},{"category","busy"},{"in_progress",true},{"request_id",id},
                         {"message",id.empty() ? "Playtest readback still running. Retry the read" :
                              "Playtest still running. Retry with the same request ID to get its result"}},{}};
            }
            std::erase(pending_, job);
            throw ForgeError(ErrorKind::Conflict, "ElForge did not dispatch the playtest in time. No action ran");
        }
        changed_.wait_until(lock, deadline);
    }
    if (job->failure) std::rethrow_exception(job->failure);
    if (!job->result) throw ForgeError(ErrorKind::Conflict, "Playtest host is stopping");
    lock.unlock();
    return *job->result;
}

void PlaytestBridge::pump() {
    Entry job;
    {
        std::lock_guard lock(mutex_);
        if (stopped_ || running_ || pending_.empty()) return;
        job = std::move(pending_.front());
        pending_.pop_front();
        if (Clock::now() >= job->startBy) return;
        running_ = job;
    }
    changed_.notify_all();

    std::optional<LiveReply> result;
    std::exception_ptr failure;
    try {
        result = handler_(job->agent, job->body);
        if (!job->id.empty()) result->document["request_id"] = job->id;
    } catch (...) {
        // Re-throw on the socket thread for normal Forge error translation.
        failure = std::current_exception();
    }
    {
        std::lock_guard lock(mutex_);
        job->result = std::move(result);
        job->failure = failure;
        if (!job->id.empty()) {
            completed_.push_back(job);
            if (completed_.size() > MaxReceipts) completed_.pop_front();
        }
        running_.reset();
    }
    changed_.notify_all();
}

void PlaytestBridge::stop() noexcept {
    {
        std::lock_guard lock(mutex_);
        stopped_ = true;
        pending_.clear();
    }
    changed_.notify_all();
}

}
