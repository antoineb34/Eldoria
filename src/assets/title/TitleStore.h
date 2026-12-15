#pragma once

#include <string_view>

#include "archive/Archive.h"
#include "cache/Cache.h"

namespace eld::title {

class TitleStore {
public:
    explicit TitleStore(const eld::cache::Cache& cache);

    const eld::archive::ArchiveFile* find(std::string_view name) const;

private:
    eld::archive::Archive archive_;
};

}
