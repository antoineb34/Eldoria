#include "definition/DefinitionArchive.h"

#include "archive/ArchiveReader.h"

namespace eld::definition {

DefinitionArchive::DefinitionArchive(const cache::Cache& cache, std::uint16_t archiveId)
    : config_(cache.open(cache::IndexId::Config)), archiveId_(archiveId) {}

std::shared_ptr<const archive::Archive> DefinitionArchive::snapshot() const {
    std::lock_guard lock(mutex_);
    if (!snapshot_) {
        snapshot_ = std::make_shared<const archive::Archive>(
            archive::ArchiveReader{}.read(config_, archiveId_));
    }
    return snapshot_;
}

void DefinitionArchive::refresh() const {
    std::lock_guard lock(mutex_);
    auto latest = archive::ArchiveReader{}.read(config_, archiveId_);
    if (!snapshot_ || latest.payload() != snapshot_->payload()) {
        snapshot_ = std::make_shared<const archive::Archive>(std::move(latest));
    }
}

void DefinitionArchive::publish(const Prepare& prepare, const Verify& verify) {
    std::lock_guard lock(mutex_);
    const archive::ArchiveReader reader;
    const auto file = config_.get(archiveId_);
    auto candidate = prepare(reader.read(file));
    verify(reader.read(candidate));
    const auto compression = reader.wrapperCompression(file);
    try {
        auto saved = reader.read(config_.replace(file, {std::move(candidate), compression}));
        verify(saved);
        snapshot_ = std::make_shared<const archive::Archive>(std::move(saved));
    } catch (...) {
        snapshot_.reset();
        throw;
    }
}

}
