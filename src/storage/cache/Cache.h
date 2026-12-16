#pragma once

#include <filesystem>
#include <functional>
#include <span>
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
    std::filesystem::path rootPath() const;

    // For an isolated, marked copy under the caller's exclusive access.
    // The callbacks edit a private candidate and verify it before and after installation.
    void editStagingCopy(std::span<const IndexId> changedIndexes,
                         const std::function<void(const Cache&)>& edit,
                         const std::function<void(const Cache&)>& verify) const;

private:
    std::filesystem::path dataPath_;
    std::vector<Index> indexes_;
};

}
