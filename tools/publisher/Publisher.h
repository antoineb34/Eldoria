#pragma once

#include <cstdint>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <nlohmann/json.hpp>

#include "cache/Cache.h"
#include "cache/NativeLayout.h"
#include "capture/SceneCapture.h"
#include "live/LiveSocket.h"
#include "publication/PublicationPlan.h"

namespace eld::publisher {

namespace fs = std::filesystem;
using Json = nlohmann::json;
using forge::live::Descriptor;

inline void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

inline Json parseDocument(const std::string& text) {
    std::vector<std::set<std::string>> objects;
    return Json::parse(text, [&](int depth, auto event, Json& value) {
        require(depth <= 36, "Release document is nested too deeply");
        if (event == Json::parse_event_t::object_start) objects.emplace_back();
        if (event == Json::parse_event_t::key)
            require(objects.back().insert(value.get<std::string>()).second, "Duplicate release property");
        if (event == Json::parse_event_t::object_end) objects.pop_back();
        return true;
    });
}

// The second read must see the very same file. Its lock stays held through
// promotion, excluding Forge's commit and review invalidation writes.
class LockedFile {
public:
    LockedFile(const fs::path& path, uid_t owner, off_t limit)
        : path_(path), file_(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)) {
        require(file_.get() >= 0 && ::flock(file_.get(), LOCK_SH | LOCK_NB) == 0,
                "Release input is missing, inaccessible or being updated");
        require(::fstat(file_.get(), &info_) == 0 && S_ISREG(info_.st_mode) &&
                !(info_.st_mode & 022) && info_.st_uid == owner && info_.st_nlink == 1 &&
                info_.st_size > 0 && info_.st_size <= limit, "Invalid or withdrawn release input");
        bytes_.resize(static_cast<std::size_t>(info_.st_size));
        std::size_t total = 0;
        while (total < bytes_.size()) {
            const auto count = ::read(file_.get(), bytes_.data() + total, bytes_.size() - total);
            if (count < 0 && errno == EINTR) continue;
            require(count > 0, "Incomplete release input");
            total += count;
        }
        checkPath();
    }

    void checkPath() const {
        struct stat named{};
        require(::lstat(path_.c_str(), &named) == 0 && named.st_dev == info_.st_dev &&
                named.st_ino == info_.st_ino && named.st_ctim.tv_sec == info_.st_ctim.tv_sec &&
                named.st_ctim.tv_nsec == info_.st_ctim.tv_nsec, "Release input changed or disappeared");
    }

    const std::string& bytes() const { return bytes_; }
    void unlock() const { require(::flock(file_.get(), LOCK_UN) == 0, "Cannot unlock release input"); }
    void checkSame(const LockedFile& previous) const {
        require(info_.st_dev == previous.info_.st_dev && info_.st_ino == previous.info_.st_ino &&
                info_.st_ctim.tv_sec == previous.info_.st_ctim.tv_sec &&
                info_.st_ctim.tv_nsec == previous.info_.st_ctim.tv_nsec && bytes_ == previous.bytes_,
                "Review changed. Prepare and review the release again.");
    }

private:
    fs::path path_;
    Descriptor file_;
    struct stat info_{};
    std::string bytes_;
};

inline void trustedDirectory(fs::path path, uid_t owner) {
    require(path.is_absolute() && path.native().find('\0') == std::string::npos &&
            path.lexically_normal() == path && fs::canonical(path) == path, "Expected a real absolute directory");
    while (true) {
        struct stat item{};
        require(::lstat(path.c_str(), &item) == 0 && S_ISDIR(item.st_mode) &&
                (item.st_uid == 0 || item.st_uid == owner) && !(item.st_mode & 022),
                "Untrusted directory in publisher configuration");
        if (path == path.root_path()) break;
        path = path.parent_path();
    }
}

struct Settings {
    fs::path project;
    fs::path source;
    fs::path releaseRoot;
    uid_t author;
};

inline uid_t account(const Json& id) {
    require(id.is_number_unsigned() && id > 0 && id.get<std::uint64_t>() < std::numeric_limits<uid_t>::max(),
            "Publisher and author must be ordinary accounts");
    return id.get<uid_t>();
}

inline Settings settings(const Json& config) {
    const auto publisher = account(config.at("publisher_uid"));
    const auto author = account(config.at("author_uid"));
    require(config.size() == 5 && publisher != author && ::getuid() == publisher && ::geteuid() == publisher &&
            ::getgid() == ::getegid(), "Run as the configured publisher, separate from the author");
    Settings result{config.at("project").get<std::string>(), config.at("source").get<std::string>(),
                    config.at("release_root").get<std::string>(), author};
    trustedDirectory(result.releaseRoot, publisher);
    trustedDirectory(result.source, publisher);
    trustedDirectory(result.project, author);
    struct stat item{};
    require(*result.releaseRoot.lexically_relative(result.source).begin() == ".." &&
            *result.source.lexically_relative(result.releaseRoot).begin() == ".." &&
            ::lstat(result.releaseRoot.c_str(), &item) == 0 && item.st_uid == publisher &&
            (item.st_mode & 07777) == 0700,
            "Release root must be a separate publisher-owned mode 0700 directory");
    require(::lstat(result.project.c_str(), &item) == 0 && item.st_uid == author,
            "Expected the configured author's project");
    return result;
}

inline fs::path destination(const fs::path& root, std::string_view name) {
    require(!name.empty() && name.size() <= 96 && name.front() != '.' &&
            name.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ._-")
                == std::string_view::npos, "Supply one release name, without a directory");
    const auto target = root / name;
    require(fs::symlink_status(target).type() == fs::file_type::not_found, "Release destination already exists");
    return target;
}

inline void syncPath(const fs::path& path) {
    Descriptor file(::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC));
    require(file.get() >= 0 && ::fsync(file.get()) == 0, "Could not sync release data");
}

class Candidate {
public:
    explicit Candidate(const fs::path& root) {
        auto pattern = (root / ".review-XXXXXX").string();
        require(::mkdtemp(pattern.data()), "Cannot create private release staging directory");
        staging_ = pattern;
    }
    ~Candidate() {
        std::error_code ignored;
        fs::remove_all(staging_, ignored);
    }
    Candidate(const Candidate&) = delete;
    Candidate& operator=(const Candidate&) = delete;

    Json build(const fs::path& source, const Json& manifest, const fs::path& target) {
        require(manifest.size() == 6 && manifest.at("format") == "eldoria.forge.release" &&
                manifest.at("version").is_number_unsigned() && manifest.at("version") == 1 &&
                manifest.at("commit_revision").is_number_unsigned() && manifest.at("commit_revision") > 0,
                "Expected a committed Forge release request");
        const auto& document = manifest.at("plan");
        const auto plan = forge::PublicationPlan::readSelfContained(document.dump());
        require(document.at("version") == 2 &&
                document.at("steps").back().at("commit") <= manifest.at("commit_revision"),
                "Expected a committed version two project plan");
        const auto work = staging_ / "cache";
        require(fs::create_directory(work), "Cannot create release candidate");
        const auto copy = [&](const fs::path& path) {
            struct stat file{};
            require(::lstat(path.c_str(), &file) == 0 && S_ISREG(file.st_mode) &&
                    (file.st_uid == 0 || file.st_uid == ::geteuid()) && !(file.st_mode & 022),
                    "Expected protected source cache files");
            fs::copy_file(path, work / path.filename());
            fs::permissions(work / path.filename(), fs::perms::owner_read | fs::perms::owner_write);
        };
        const cache::Cache original(source);
        copy(source / cache::NativeLayout::files.front());
        for (const auto& index : original.list()) copy(index.path);
        require(bool(std::ofstream(work / ".asset-pipeline-copy")), "Cannot mark private cache copy");
        const auto result = plan.publish(cache::Cache(work), manifest.at("source_snapshot").get<std::string>(),
                                         manifest.at("candidate_snapshot").get<std::string>());
        fs::remove(work / ".asset-pipeline-copy");
        require(bool(std::ofstream(work / ".eldoria-immutable-base")), "Cannot protect candidate");
        for (const auto& entry : fs::directory_iterator(work)) {
            fs::permissions(entry.path(), fs::perms::owner_read);
            syncPath(entry.path());
        }
        syncPath(work);
        auto review = Json::parse(forge::writePublicationResult(result, false));
        review["commit_revision"] = manifest.at("commit_revision");
        review["destination"] = target.string();
        review["plan_fingerprint"] = forge::contentFingerprint(plan.document());
        return review;
    }

    void promote(const fs::path& source, const Json& review, const LockedFile& request) const {
        const auto work = staging_ / "cache";
        const fs::path target = review.at("destination").get<std::string>();
        require(forge::cacheFingerprint(source) == review.at("source_snapshot").get<std::string>() &&
                forge::cacheFingerprint(work) == review.at("candidate_snapshot").get<std::string>(),
                "Cache changed after review");
        request.checkPath();
        require(::renameat2(AT_FDCWD, work.c_str(), AT_FDCWD, target.c_str(), RENAME_NOREPLACE) == 0,
                "Cannot install release. Destination may already exist.");
        Descriptor parent(::open(target.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
        require(parent.get() >= 0 && ::fsync(parent.get()) == 0,
                "Release is installed, but directory durability could not be verified");
    }

private:
    fs::path staging_;
};

}
