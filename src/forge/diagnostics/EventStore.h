#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

namespace eld::forge::diagnostics {

inline constexpr std::string_view EventFormat = "eldoria.forge.diagnostic-event";
inline constexpr unsigned EventVersion = 1;

struct Retention {
    std::size_t segmentBytes = 2 * 1024 * 1024;
    std::size_t segments = 8;
    std::int64_t hours = 168;
    static Retention fromEnvironment() noexcept;
};

struct Snapshot {
    std::string session;
    std::vector<nlohmann::json> events;
    std::size_t files = 0;
    std::size_t bytes = 0;
    std::size_t skippedRecords = 0;
    std::size_t expiredRecords = 0;
};

class EventStore {
public:
    explicit EventStore(std::filesystem::path directory, Retention retention = Retention::fromEnvironment());
    ~EventStore();

    const std::filesystem::path& directory() const noexcept { return directory_; }
    const std::string& session() const noexcept { return session_; }
    const std::string& producer() const noexcept { return producer_; }
    void submit(nlohmann::json event) noexcept;
    void flush();
    auto dropped() const noexcept { return dropped_.load(); }

    static Snapshot read(const std::filesystem::path& directory, Retention retention = Retention::fromEnvironment());

private:
    void run(std::stop_token stop);
    void append(const std::deque<nlohmann::json>& events);

    std::filesystem::path directory_;
    Retention retention_;
    std::string session_;
    std::string producer_;
    std::mutex mutex_;
    std::condition_variable_any ready_;
    std::deque<nlohmann::json> pending_;
    bool writing_ = false;
    std::atomic<std::uint64_t> dropped_ = 0;
    std::jthread writer_;
};

std::int64_t timestampMs() noexcept;
std::string randomId();
std::filesystem::path standaloneDiagnosticsDirectory();
bool diagnosticsDisabled() noexcept;

}
