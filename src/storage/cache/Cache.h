#pragma once

#include <filesystem>
#include <functional>
#include <vector>

#include "Index.h"
#include "Store.h"

namespace eld::cache {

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
        const std::function<void(const Cache&)>& verify
    ) const;

private:
    std::filesystem::path dataPath_;
    std::vector<Index> indexes_;
};

}
