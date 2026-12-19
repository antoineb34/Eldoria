#include "../../diagnostics/Profile.h"

#include "Store.h"

#include <cerrno>
#include <system_error>
#include <utility>

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include "Cache.h"
#include "IndexReader.h"

namespace eld::cache {
namespace {

void requireMutableCache(const std::filesystem::path& dataPath) {
    const auto root = std::filesystem::canonical(dataPath).parent_path();
    if (std::filesystem::symlink_status(root / ".eldoria-immutable-base").type() != std::filesystem::file_type::not_found) {
        throw std::logic_error("Cannot write an immutable Eldoria base cache");
    }
}

class DataLock {
public:
    DataLock(const std::filesystem::path& path, int mode)
        : fd_(::open(path.c_str(), O_RDONLY | O_CLOEXEC)) {
        if (fd_ < 0) {
            throw std::system_error(errno, std::generic_category(), "Open cache DAT for locking");
        }
        while (::flock(fd_, mode) != 0) {
            if (errno != EINTR) {
                const int error = errno;
                ::close(fd_);
                throw std::system_error(error, std::generic_category(), "Lock cache DAT");
            }
        }
    }

    DataLock(const DataLock&) = delete;
    DataLock& operator=(const DataLock&) = delete;
    ~DataLock() { ::close(fd_); }

private:
    int fd_;
};

}

Store::Store(
    std::filesystem::path dataPath,
    Index index,
    std::vector<Index> indexes,
    std::optional<std::weak_ptr<const std::thread::id>> stagedEdit
)
    : dataPath_(std::move(dataPath)),
      index_(std::move(index)),
      stagedEdit_(std::move(stagedEdit)),
      writer_(std::move(indexes)) {
}

File Store::get(
    std::uint16_t fileId
) const {
    eld::diagnostics::Scope timing(eld::diagnostics::Stage::CacheRead);
    const DataLock lock(dataPath_, LOCK_SH);
    auto file = reader_.readFile(dataPath_, index_, fileId);
    timing.bytes(file.entry().size);
    return file;
}

std::optional<FileEntry> Store::find(
    std::uint16_t fileId
) const {
    const DataLock lock(dataPath_, LOCK_SH);
    const std::optional<IndexEntry> entry =
        reader_.findEntry(
            index_,
            fileId
        );

    if (!entry.has_value()) {
        return std::nullopt;
    }

    return FileEntry{
        .fileId = fileId,
        .indexEntry = *entry
    };
}

std::vector<FileEntry> Store::list() const {
    const DataLock lock(dataPath_, LOCK_SH);
    IndexReader reader(index_);
    std::vector<FileEntry> entries;

    for (std::size_t slot = 0; slot < reader.entryCount(); ++slot) {
        const auto fileId = static_cast<std::uint16_t>(slot);
        const auto entry = reader.find(fileId);
        if (entry.has_value()) {
            entries.push_back(FileEntry{
                .fileId = fileId,
                .indexEntry = *entry
            });
        }
    }

    return entries;
}

bool Store::contains(
    std::uint16_t fileId
) const {
    return find(
        fileId
    ).has_value();
}

std::size_t Store::count() const {
    const DataLock lock(dataPath_, LOCK_SH);
    IndexReader reader(index_);
    std::size_t occupiedCount = 0;

    for (std::size_t slot = 0; slot < reader.entryCount(); ++slot) {
        if (reader.find(static_cast<std::uint16_t>(slot)).has_value()) {
            ++occupiedCount;
        }
    }

    return occupiedCount;
}

std::size_t Store::slotCount() const {
    const DataLock lock(dataPath_, LOCK_SH);
    return IndexReader(index_).entryCount();
}

std::uint16_t Store::create(
    FileData data,
    FileIdAllocationPolicy policy
) {
    const eld::diagnostics::Scope timing(eld::diagnostics::Stage::CacheWrite, data.bytes.size());
    if (stagedEdit_) Cache::requireStagedWrite(stagedEdit_);
    const DataLock lock(dataPath_, LOCK_EX);
    requireMutableCache(dataPath_);
    return writer_.createFile(
        dataPath_,
        index_,
        std::move(data),
        policy
    );
}

void Store::update(
    std::uint16_t fileId,
    FileData data
) {
    const eld::diagnostics::Scope timing(eld::diagnostics::Stage::CacheWrite, data.bytes.size());
    if (stagedEdit_) Cache::requireStagedWrite(stagedEdit_);
    const DataLock lock(dataPath_, LOCK_EX);
    requireMutableCache(dataPath_);
    writer_.updateFile(
        dataPath_,
        index_,
        fileId,
        std::move(data)
    );
}

File Store::replace(const File& expected, FileData data) {
    const eld::diagnostics::Scope timing(eld::diagnostics::Stage::CacheWrite, data.bytes.size());
    if (stagedEdit_) Cache::requireStagedWrite(stagedEdit_);
    const DataLock lock(dataPath_, LOCK_EX);
    requireMutableCache(dataPath_);
    const auto entry = reader_.findEntry(index_, expected.id());
    if (!entry || entry->firstSector != expected.entry().firstSector || entry->size != expected.entry().size) {
        throw WriteConflict();
    }
    writer_.updateFile(dataPath_, index_, expected.id(), std::move(data));
    return reader_.readFile(dataPath_, index_, expected.id());
}

}
