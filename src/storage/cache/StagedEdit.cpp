#include "Cache.h"
#include "LayoutProbe.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <system_error>

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

namespace eld::cache {
namespace {

namespace fs = std::filesystem;

#ifdef __linux__
class ParentLock {
public:
    explicit ParentLock(const fs::path& path)
        : descriptor_(::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC)) {
        if (descriptor_ < 0) {
            throw std::system_error(errno, std::generic_category(), "Open staging parent");
        }
        while (::flock(descriptor_, LOCK_EX) != 0) {
            if (errno != EINTR) {
                const auto error = errno;
                ::close(descriptor_);
                throw std::system_error(error, std::generic_category(), "Lock staging parent");
            }
        }
    }
    ~ParentLock() { ::close(descriptor_); }
    ParentLock(const ParentLock&) = delete;
    ParentLock& operator=(const ParentLock&) = delete;

private:
    int descriptor_;
};

class ScratchDirectory {
public:
    explicit ScratchDirectory(const fs::path& parent) {
        auto pattern = (parent / ".cache-edit-XXXXXX").string();
        if (::mkdtemp(pattern.data()) == nullptr) {
            throw std::system_error(errno, std::generic_category(), "Create cache candidate directory");
        }
        path = pattern;
    }
    ~ScratchDirectory() {
        if (!preserve) {
            std::error_code ignored;
            fs::remove_all(path, ignored);
        }
    }
    ScratchDirectory(const ScratchDirectory&) = delete;
    ScratchDirectory& operator=(const ScratchDirectory&) = delete;

    fs::path path;
    bool preserve = false;
};
#endif

}

void Cache::requireStagedWrite() const {
    requireStagedWrite(stagedEdit_);
}

void Cache::requireStagedWrite(const std::optional<std::weak_ptr<const std::thread::id>>& edit) {
    const auto owner = edit ? edit->lock() : nullptr;
    if (!owner || *owner != std::this_thread::get_id()) {
        throw std::logic_error("Publication requires an active Storage candidate on its editing thread");
    }
}

void Cache::editStaged(
    const std::function<void(const Cache&)>& edit,
    const std::function<void(const Cache&)>& verify, StagedEditMode mode
) const {
#ifdef __linux__
    if (isStagedCandidate()) {
        throw std::logic_error("A staged candidate cannot publish another directory");
    }
    const auto root = fs::absolute(dataPath_).lexically_normal().parent_path();
    const ParentLock lock(root.parent_path());
    if (fs::symlink_status(fs::canonical(root) / ".eldoria-immutable-base").type() != fs::file_type::not_found) {
        throw std::logic_error("Cannot stage an immutable Eldoria base cache");
    }
    if (!fs::is_directory(fs::symlink_status(root)) ||
        !fs::is_regular_file(fs::symlink_status(root / ".asset-pipeline-copy"))) {
        throw std::invalid_argument("Multi-record edits require a marked, isolated cache copy");
    }
    if (!fs::is_regular_file(fs::symlink_status(dataPath_))) {
        throw std::invalid_argument("Staged cache DAT must be a regular file");
    }
    for (const auto& index : indexes_) {
        if (!fs::is_regular_file(fs::symlink_status(index.path))) {
            throw std::invalid_argument("Staged cache indexes must be regular files");
        }
    }

    requireNativeLayout(root);
    ScratchDirectory staging(root.parent_path());
    const auto candidate = staging.path / "cache";
    fs::copy(root, candidate, fs::copy_options::recursive | fs::copy_options::copy_symlinks);
    Cache working(candidate);
    std::vector<std::pair<fs::path, fs::perms>> permissions;
    const auto makeWritable = [&](const fs::path& path) {
        permissions.emplace_back(path, fs::status(path).permissions());
        fs::permissions(path, fs::perms::owner_write, fs::perm_options::add);
    };
    makeWritable(working.dataPath_);
    for (const auto& index : working.indexes_) {
        makeWritable(index.path);
    }
    {
        const auto editThread = std::make_shared<const std::thread::id>(std::this_thread::get_id());
        working.stagedEdit_ = editThread;
        edit(working);
    }
    for (const auto& [path, mode] : permissions) {
        fs::permissions(path, mode);
    }
    const auto verifyReadOnly = [&](const fs::path& path) {
        Cache cold(path);
        cold.stagedEdit_ = working.stagedEdit_;
        verify(cold);
    };
    verifyReadOnly(candidate);
    if (mode == StagedEditMode::Validate) return;
    // Keep a newly added index or data file from being lost with the old root.
    requireNativeLayout(root);
    // Both names are on one filesystem. The candidate becomes visible as a complete directory.
    if (::renameat2(AT_FDCWD, candidate.c_str(), AT_FDCWD, root.c_str(), RENAME_EXCHANGE) != 0) {
        throw std::system_error(errno, std::generic_category(), "Publish isolated cache edit");
    }
    try {
        verifyReadOnly(root);
    } catch (...) {
        if (::renameat2(AT_FDCWD, candidate.c_str(), AT_FDCWD, root.c_str(), RENAME_EXCHANGE) != 0) {
            staging.preserve = true;
            throw std::system_error(errno, std::generic_category(),
                "Restore isolated cache from " + candidate.string());
        }
        throw;
    }
#else
    (void)edit;
    (void)verify;
    (void)mode;
    throw std::runtime_error("Isolated cache publication requires atomic directory exchange");
#endif
}

}
