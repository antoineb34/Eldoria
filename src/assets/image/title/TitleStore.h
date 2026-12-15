#pragma once

#include <span>

#include "archive/Archive.h"
#include "cache/Cache.h"

namespace eld::assets::image {

class TitleStore {
public:
    explicit TitleStore(const eld::cache::Cache& cache);

    std::span<const std::uint8_t> jpegBytes() const;

private:
    eld::archive::Archive archive_;
};

}
