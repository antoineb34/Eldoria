#include "image/title/TitleStore.h"

#include "archive/ArchiveReader.h"
#include "image/title/TitleArchive.h"

namespace eld::assets::image {

TitleStore::TitleStore(const cache::Cache& cache)
    : config_(cache.open(cache::IndexId::Config)) {}

std::shared_ptr<const std::vector<std::uint8_t>> TitleStore::jpegBytes() const {
    std::lock_guard lock(mutex_);
    if (!archive_) {
        archive_ = std::make_shared<const archive::Archive>(archive::ArchiveReader{}.read(config_, TitleArchiveId));
    }
    return {archive_, &archive_->get(TitleJpegName).payload};
}

void TitleStore::refresh() {
    std::lock_guard lock(mutex_);
    auto snapshot = archive::ArchiveReader{}.read(config_, TitleArchiveId);
    if (archive_ && archive_->payload() == snapshot.payload()) return;
    // Check the JPEG member before replacing the visible archive snapshot.
    snapshot.get(TitleJpegName);
    archive_ = std::make_shared<const archive::Archive>(std::move(snapshot));
}

}
