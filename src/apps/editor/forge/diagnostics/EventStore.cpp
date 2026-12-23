#include "diagnostics/EventStore.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <fcntl.h>
#include <ranges>
#include <stdexcept>
#include <string_view>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <openssl/rand.h>

namespace eld::forge::diagnostics {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;

constexpr std::size_t MaxRecordBytes = 64 * 1024;
constexpr std::size_t MaxPending = 256;
constexpr std::string_view SegmentPrefix = "events-";
constexpr std::string_view SegmentSuffix = ".jsonl";

class File {
public:
    File(const fs::path& path, int flags)
        : fd_(::open(path.c_str(), flags | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600)) {
        struct stat stat{};
        if (fd_ >= 0 && ::fstat(fd_, &stat) == 0 && S_ISREG(stat.st_mode) && stat.st_uid == ::geteuid() &&
            (stat.st_mode & 077) == 0 && stat.st_nlink == 1) return;
        if (fd_ >= 0) ::close(fd_);
        throw std::runtime_error("Cannot open private Forge diagnostics file");
    }
    ~File() { ::close(fd_); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;

    int fd() const noexcept { return fd_; }
    void lock(int mode) const {
        while (::flock(fd_, mode) != 0) {
            if (errno != EINTR) throw std::runtime_error("Cannot lock Forge diagnostics");
        }
    }
    void write(std::string_view bytes) const {
        while (!bytes.empty()) {
            const auto count = ::write(fd_, bytes.data(), bytes.size());
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) throw std::runtime_error("Cannot write Forge diagnostics");
            bytes.remove_prefix(static_cast<std::size_t>(count));
        }
    }

private:
    int fd_;
};

void checkDirectory(const fs::path& path, bool create) {
    if (create && ::mkdir(path.c_str(), 0700) != 0 && errno != EEXIST) {
        throw std::runtime_error("Cannot create Forge diagnostics directory");
    }
    struct stat stat{};
    if (::lstat(path.c_str(), &stat) != 0 || !S_ISDIR(stat.st_mode) ||
        stat.st_uid != ::geteuid() || (stat.st_mode & 077) != 0) {
        throw std::runtime_error("Forge diagnostics requires a private directory owned by the current user");
    }
}

std::string readSession(const File& lock) {
    std::array<char, 33> data{};
    const auto length = ::pread(lock.fd(), data.data(), data.size(), 0);
    if (length == 0) return {};
    if (length != 32 || !std::ranges::all_of(std::string_view(data.data(), 32), [](char ch) {
            return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
        })) throw std::runtime_error("Invalid Forge diagnostic session identifier");
    return {data.data(), 32};
}

template<class Number>
Number setting(const char* name, Number fallback, Number min, Number max) noexcept {
    if (const char* entry = std::getenv(name)) {
        const std::string_view value(entry);
        Number result{};
        const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
        if (error == std::errc{} && end == value.data() + value.size()) return std::clamp(result, min, max);
    }
    return fallback;
}

struct Segment {
    std::uint64_t id;
    fs::path path;
};

std::vector<Segment> segments(const fs::path& directory) {
    std::vector<Segment> result;
    for (const auto& entry : fs::directory_iterator(directory)) {
        const auto name = entry.path().filename().string();
        const std::string_view word(name);
        if (!word.starts_with(SegmentPrefix) || !word.ends_with(SegmentSuffix)) continue;
        const auto number = word.substr(SegmentPrefix.size(), word.size() - SegmentPrefix.size() - SegmentSuffix.size());
        std::uint64_t id = 0;
        const auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), id);
        if (error == std::errc{} && end == number.data() + number.size() && std::to_string(id) == number) {
            result.push_back({id, entry.path()});
        }
    }
    std::ranges::sort(result, {}, &Segment::id);
    return result;
}

bool expired(const fs::path& path, const Retention& retention) {
    return fs::file_time_type::clock::now() - fs::last_write_time(path) > std::chrono::hours(retention.hours);
}

std::size_t repairTail(const File& file) {
    const auto size = ::lseek(file.fd(), 0, SEEK_END);
    if (size < 0) throw std::runtime_error("Cannot seek Forge diagnostics log");
    if (!size) return 0;
    char last = '\0';
    if (::pread(file.fd(), &last, 1, size - 1) != 1) throw std::runtime_error("Cannot read Forge diagnostics tail");
    if (last == '\n') return static_cast<std::size_t>(size);
    std::array<char, MaxRecordBytes> tail{};
    const auto length = std::min<off_t>(size, tail.size());
    if (::pread(file.fd(), tail.data(), length, size - length) != length) {
        throw std::runtime_error("Cannot read incomplete Forge diagnostic record");
    }
    const auto newline = std::string_view(tail.data(), length).find_last_of('\n');
    const auto complete = newline == std::string_view::npos ? 0 : size - length + static_cast<off_t>(newline) + 1;
    if (::ftruncate(file.fd(), complete) != 0) throw std::runtime_error("Cannot repair Forge diagnostics tail");
    return static_cast<std::size_t>(complete);
}

bool validEvent(const Json& event, std::string_view session) {
    if (!event.is_object() || event.at("format") != EventFormat || event.at("version") != EventVersion ||
        event.at("session") != session || !event.at("timestamp_ms").is_number_integer()) return false;
    for (const auto key : {"kind","operation_id","category","source","status"}) {
        if (!event.at(key).is_string()) return false;
    }
    for (const auto key : {"agent","target","operation","command","correlation_id","request_id"}) {
        if (event.contains(key) && !event.at(key).is_string()) return false;
    }
    for (const auto key : {"duration_us","execution_us","queue_wait_us","process_peak_rss_kib",
                           "command_count","draft_revision","preview_revision"}) {
        if (event.contains(key) && !event.at(key).is_number_unsigned()) return false;
    }
    for (const auto key : {"retry","command_details_truncated"}) {
        if (event.contains(key) && !event.at(key).is_boolean()) return false;
    }
    if (event.contains("commands") && !event.at("commands").is_array()) return false;
    return true;
}

}

std::int64_t timestampMs() noexcept {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string randomId() {
    std::array<unsigned char, 16> data{};
    if (RAND_bytes(data.data(), static_cast<int>(data.size())) != 1) {
        throw std::runtime_error("Cannot generate Forge diagnostic identifier");
    }
    constexpr std::string_view hex = "0123456789abcdef";
    std::string id;
    for (const auto byte : data) {
        id += hex[byte >> 4];
        id += hex[byte & 15];
    }
    return id;
}

Retention Retention::fromEnvironment() noexcept {
    Retention result;
    result.segmentBytes = setting<std::size_t>("ELDORIA_FORGE_DIAGNOSTICS_SEGMENT_BYTES", result.segmentBytes,
        MaxRecordBytes, 4 * 1024 * 1024);
    result.segments = setting<std::size_t>("ELDORIA_FORGE_DIAGNOSTICS_SEGMENTS", result.segments, 1, 16);
    result.hours = setting<std::int64_t>("ELDORIA_FORGE_DIAGNOSTICS_RETENTION_HOURS", result.hours, 1, 24 * 365);
    return result;
}

std::filesystem::path standaloneDiagnosticsDirectory() {
    if (const char* directory = std::getenv("ELDORIA_FORGE_DIAGNOSTICS_DIR"); directory && *directory) return directory;
    return {};
}

bool diagnosticsDisabled() noexcept {
    const char* enabled = std::getenv("ELDORIA_FORGE_DIAGNOSTICS");
    return enabled && std::string_view(enabled) == "0";
}

EventStore::EventStore(fs::path directory, Retention retention)
    : directory_(std::move(directory)), retention_(retention), producer_(randomId()) {
    if (!retention_.segments || !retention_.hours || !retention_.segmentBytes) {
        throw std::invalid_argument("Invalid Forge diagnostic retention");
    }
    checkDirectory(directory_, true);
    {
        const File lock(directory_ / "session", O_CREAT | O_RDWR);
        lock.lock(LOCK_EX);
        try {
            session_ = readSession(lock);
        } catch (const std::runtime_error&) {
            if (!segments(directory_).empty() || ::ftruncate(lock.fd(), 0) != 0) throw;
        }
        if (session_.empty()) {
            session_ = randomId();
            lock.write(session_);
            if (::fdatasync(lock.fd()) != 0) throw std::runtime_error("Cannot sync Forge diagnostic session");
        }
    }
    writer_ = std::jthread([this](std::stop_token stop) { run(stop); });
}

EventStore::~EventStore() {
    writer_.request_stop();
    writer_.join();
}

void EventStore::submit(Json event) noexcept {
    try {
        std::lock_guard lock(mutex_);
        if (pending_.size() == MaxPending) {
            ++dropped_;
            return;
        }
        pending_.push_back(std::move(event));
        ready_.notify_all();
    } catch (...) {
        ++dropped_;
    }
}

void EventStore::flush() {
    std::unique_lock lock(mutex_);
    ready_.wait(lock, [&] { return pending_.empty() && !writing_; });
}

void EventStore::run(std::stop_token stop) {
    std::deque<Json> batch;
    while (true) {
        {
            std::unique_lock lock(mutex_);
            ready_.wait(lock, stop, [&] { return !pending_.empty(); });
            if (pending_.empty()) return;
            ready_.wait_for(lock, stop, std::chrono::milliseconds(2), [&] { return pending_.size() >= MaxPending / 2; });
            batch.swap(pending_);
            writing_ = true;
        }
        try {
            append(batch);
        } catch (...) {
            dropped_ += batch.size();
        }
        batch.clear();
        {
            std::lock_guard lock(mutex_);
            writing_ = false;
        }
        ready_.notify_all();
    }
}

void EventStore::append(const std::deque<Json>& events) {
    const File lock(directory_ / "session", O_RDONLY);
    lock.lock(LOCK_EX);
    auto files = segments(directory_);
    auto next = files.empty() ? 1 : files.back().id + 1;
    std::erase_if(files, [&](const Segment& segment) {
        if (!expired(segment.path, retention_)) return false;
        fs::remove(segment.path);
        return true;
    });
    auto trim = [&](std::size_t keep) {
        while (files.size() > keep) {
            fs::remove(files.front().path);
            files.erase(files.begin());
        }
    };
    trim(retention_.segments);
    std::unique_ptr<File> file;
    std::size_t bytes = 0;
    if (!files.empty()) {
        file = std::make_unique<File>(files.back().path, O_RDWR | O_APPEND);
        bytes = repairTail(*file);
    }
    for (const auto& event : events) {
        const auto record = event.dump(-1, ' ', false, Json::error_handler_t::replace) + '\n';
        if (record.size() > std::min(MaxRecordBytes, retention_.segmentBytes)) {
            ++dropped_;
            continue;
        }
        if (!file || bytes + record.size() > retention_.segmentBytes) {
            const auto name = std::string(SegmentPrefix) + std::to_string(next) + std::string(SegmentSuffix);
            trim(retention_.segments - 1);
            file = std::make_unique<File>(directory_ / name, O_CREAT | O_EXCL | O_WRONLY | O_APPEND);
            files.push_back({next++, directory_ / name});
            bytes = 0;
        }
        file->write(record);
        bytes += record.size();
    }
}

Snapshot EventStore::read(const fs::path& directory, Retention retention) {
    checkDirectory(directory, false);
    const File lock(directory / "session", O_RDONLY);
    lock.lock(LOCK_SH);
    Snapshot result;
    result.session = readSession(lock);
    const auto cutoff = timestampMs() - std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::hours(retention.hours)).count();
    const auto files = segments(directory);
    const auto first = files.size() > 16 ? files.end() - 16 : files.begin();
    for (const auto& entry : std::ranges::subrange(first,files.end())) {
        if (expired(entry.path, retention)) continue;
        const File file(entry.path, O_RDONLY);
        const auto size = ::lseek(file.fd(), 0, SEEK_END);
        if (size < 0 || size > 4 * 1024 * 1024) {
            ++result.skippedRecords;
            continue;
        }
        std::string data(static_cast<std::size_t>(size), '\0');
        if (::pread(file.fd(), data.data(), data.size(), 0) != size) {
            ++result.skippedRecords;
            continue;
        }
        ++result.files;
        result.bytes += data.size();
        std::string_view lines(data);
        while (!lines.empty()) {
            const auto newline = lines.find('\n');
            if (newline == std::string_view::npos) {
                ++result.skippedRecords;
                break;
            }
            const auto line = lines.substr(0, newline);
            lines.remove_prefix(newline + 1);
            if (line.size() > MaxRecordBytes) {
                ++result.skippedRecords;
                continue;
            }
            try {
                auto event = Json::parse(line, [](int depth, auto, auto&) { return depth < 24; }, false);
                if (!validEvent(event,result.session)) {
                    ++result.skippedRecords;
                    continue;
                }
                if (event.at("timestamp_ms").get<std::int64_t>() < cutoff) ++result.expiredRecords;
                else result.events.push_back(std::move(event));
            } catch (const Json::exception&) {
                ++result.skippedRecords;
            }
        }
    }
    std::stable_sort(result.events.begin(), result.events.end(), [](const Json& first, const Json& second) {
        return first.at("timestamp_ms") < second.at("timestamp_ms");
    });
    return result;
}

}
