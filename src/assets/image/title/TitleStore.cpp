#include "image/title/TitleStore.h"

#include "archive/ArchiveReader.h"

namespace eld::assets::image {

TitleStore::TitleStore(const eld::cache::Cache& cache)
    : archive_(eld::archive::ArchiveReader{}.read(cache.open(eld::cache::IndexId::Config), 1)) {}

std::span<const std::uint8_t> TitleStore::jpegBytes() const {
    return archive_.get("title.dat").payload;
}

}
