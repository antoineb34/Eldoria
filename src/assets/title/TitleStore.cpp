#include "title/TitleStore.h"

#include "archive/ArchiveReader.h"

namespace eld::title {

TitleStore::TitleStore(const eld::cache::Cache& cache)
    : archive_(eld::archive::ArchiveReader{}.read(cache.open(eld::cache::IndexId::Config), 1)) {}

const eld::archive::ArchiveFile* TitleStore::find(std::string_view name) const {
    return archive_.find(name);
}

}
