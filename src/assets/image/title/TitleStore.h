#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include "archive/Archive.h"
#include "cache/Cache.h"

namespace eld::assets::image {

class TitleStore {
public:
    explicit TitleStore(const cache::Cache& cache);

    std::shared_ptr<const std::vector<std::uint8_t>> jpegBytes() const;
    void refresh();

private:
    cache::Store config_;
    mutable std::mutex mutex_;
    mutable std::shared_ptr<const archive::Archive> archive_;
};

}
