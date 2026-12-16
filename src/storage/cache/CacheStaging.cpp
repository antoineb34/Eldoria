#include "Cache.h"

#include <array>
#include <algorithm>
#include <cerrno>
#include <system_error>
#include <utility>

#include <sys/stat.h>

namespace eld::cache {
namespace {
namespace fs = std::filesystem;

class TemporaryDirectory {
public:
    explicit TemporaryDirectory(fs::path path) : path_(std::move(path)) {
        if (!fs::create_directory(path_)) {
            throw WriteConflict();
        }
    }

    ~TemporaryDirectory() {
        if (!retained_) {
            std::error_code ignored;
            fs::remove_all(path_, ignored);
        }
    }

    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

    const fs::path& path() const { return path_; }
    void retain() { retained_ = true; }

private:
    fs::path path_;
    bool retained_ = false;
};

auto fingerprint(const fs::path& path) {
    struct stat status{};
    if (::lstat(path.c_str(), &status) != 0) {
        throw std::system_error(errno, std::generic_category(), "Inspect staging cache " + path.string());
    }
    if (!S_ISREG(status.st_mode)) {
        throw std::invalid_argument("Cache publication requires copied regular files: " + path.string());
    }
    return std::array<std::uintmax_t, 7>{
        status.st_dev, status.st_ino, static_cast<std::uintmax_t>(status.st_size),
        static_cast<std::uintmax_t>(status.st_mtim.tv_sec), static_cast<std::uintmax_t>(status.st_mtim.tv_nsec),
        static_cast<std::uintmax_t>(status.st_ctim.tv_sec), static_cast<std::uintmax_t>(status.st_ctim.tv_nsec)
    };
}
}

void Cache::editStagingCopy(std::span<const IndexId> changedIndexes,
                            const std::function<void(const Cache&)>& edit,
                            const std::function<void(const Cache&)>& verify) const {
    const auto root = rootPath();
    if (!fs::is_regular_file(root / ".asset-pipeline-copy")) {
        throw std::invalid_argument("Multi-record cache writes require a marked, isolated staging copy");
    }

    TemporaryDirectory lock(root / ".cache-publication");
    const auto candidate = lock.path() / "candidate";
    const auto backup = lock.path() / "original";
    fs::create_directory(candidate);
    fs::create_directory(backup);

    std::vector<fs::path> allFiles{dataPath_};
    for (const auto& index : indexes_) {
        allFiles.push_back(index.path);
    }
    std::vector<fs::path> replacements{dataPath_};
    for (const auto id : changedIndexes) {
        const auto index = std::ranges::find(indexes_, id, &Index::id);
        if (index == indexes_.end() || std::ranges::find(replacements, index->path) != replacements.end()) {
            throw std::invalid_argument("Invalid or duplicate staging cache index");
        }
        replacements.push_back(index->path);
    }

    std::vector<decltype(fingerprint(dataPath_))> fingerprints;
    for (const auto& source : allFiles) {
        fingerprints.push_back(fingerprint(source));
        const auto copy = candidate / source.filename();
        fs::copy_file(source, copy);
        fs::permissions(copy, fs::perms::owner_write, fs::perm_options::add);
    }

    edit(Cache(candidate));
    verify(Cache(candidate));
    for (std::size_t i = 0; i < allFiles.size(); ++i) {
        if (fingerprint(allFiles[i]) != fingerprints[i]) {
            throw WriteConflict();
        }
    }

    for (const auto& target : replacements) {
        fs::create_hard_link(target, backup / target.filename());
    }
    std::size_t installed = 0;
    try {
        for (const auto& target : replacements) {
            fs::rename(candidate / target.filename(), target);
            ++installed;
        }
        verify(Cache(root));
    } catch (...) {
        bool recoveryNeeded = false;
        while (installed > 0) {
            const auto& target = replacements[--installed];
            std::error_code error;
            fs::rename(backup / target.filename(), target, error);
            recoveryNeeded |= static_cast<bool>(error);
        }
        if (recoveryNeeded) {
            lock.retain();
            throw std::runtime_error("Staging cache rollback requires recovery from " + backup.string());
        }
        throw;
    }
}

}
