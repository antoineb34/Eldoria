#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include "archive/Archive.h"
#include "cache/Cache.h"

namespace eld::definition {

// A shared configuration snapshot. Storage owns the conditional file replacement.
class DefinitionArchive {
public:
    explicit DefinitionArchive(const cache::Cache& cache, std::uint16_t archiveId = 2);

    std::shared_ptr<const archive::Archive> snapshot() const;
    void refresh() const;

    using Prepare = std::function<std::vector<std::uint8_t>(const archive::Archive&)>;
    using Verify = std::function<void(const archive::Archive&)>;
    void publish(const Prepare& prepare, const Verify& verify);

private:
    cache::Store config_;
    std::uint16_t archiveId_;
    mutable std::mutex mutex_;
    mutable std::shared_ptr<const archive::Archive> snapshot_;
};

}
