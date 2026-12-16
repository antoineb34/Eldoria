#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

#include "Index.h"
#include "Store.h"

namespace eld::cache {

enum class StagedEditMode { Publish, Validate };

class Cache {
public:
    explicit Cache(
        const std::filesystem::path& rootPath
    );

    Store open(
        IndexId indexId
    ) const;

    const std::vector<Index>& list() const;

    // Edit a marked, exclusively owned working copy. Verify before and after
    // publishing the complete directory. Failures leave the original intact
    // unless the filesystem also rejects the rollback.
    void editStaged(
        const std::function<void(const Cache&)>& edit,
        const std::function<void(const Cache&)>& verify,
        StagedEditMode mode = StagedEditMode::Publish
    ) const;

    // Candidate copies retain the identity of their edit, including after it expires.
    bool isStagedCandidate() const noexcept { return stagedEdit_.has_value(); }
    void requireStagedWrite() const;

private:
    friend class Store;
    static void requireStagedWrite(const std::optional<std::weak_ptr<const std::thread::id>>& edit);

    std::optional<std::weak_ptr<const std::thread::id>> stagedEdit_;
    std::filesystem::path dataPath_;
    std::vector<Index> indexes_;
};

}
