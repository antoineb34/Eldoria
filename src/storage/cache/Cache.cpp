#include "Cache.h"
#include "LayoutProbe.h"
#include "NativeLayout.h"

#include <algorithm>
#include <stdexcept>

namespace eld::cache {

Cache::Cache(
    const std::filesystem::path& rootPath
)
    : dataPath_(rootPath / NativeLayout::files.front()) {
    requireNativeLayout(rootPath);
    indexes_.reserve(NativeLayout::indexes.size());
    for (const auto id : NativeLayout::indexes) {
        const auto name = NativeLayout::files[static_cast<std::size_t>(id) + 1];
        indexes_.push_back(Index{id, rootPath / name});
    }
}

void NativeLayout::copyFiles(
    const std::filesystem::path& source,
    const std::filesystem::path& destination,
    std::filesystem::perms addedPermissions
) {
    namespace fs = std::filesystem;
    requireNativeLayout(source);
    for (const auto name : files) {
        const auto target = destination / name;
        fs::copy_file(source / name, target);
        if (addedPermissions != fs::perms::none) {
            fs::permissions(target, addedPermissions, fs::perm_options::add);
        }
    }
}

Store Cache::open(
    IndexId indexId
) const {
    const auto iterator = std::find_if(
        indexes_.cbegin(),
        indexes_.cend(),
        [indexId](const Index& index) {
            return index.id == indexId;
        }
    );

    if (iterator == indexes_.cend()) {
        throw std::out_of_range(
            "Cache index does not exist"
        );
    }

    return Store{
        dataPath_,
        *iterator,
        indexes_,
        stagedEdit_
    };
}

const std::vector<Index>& Cache::list() const {
    return indexes_;
}

}
