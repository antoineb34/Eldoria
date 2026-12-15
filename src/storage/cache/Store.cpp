#include "Store.h"

#include <utility>

#include "IndexReader.h"

namespace eld::cache {

Store::Store(
    std::filesystem::path dataPath,
    Index index
)
    : Store(std::move(dataPath), std::move(index), {}) {
}

Store::Store(
    std::filesystem::path dataPath,
    Index index,
    std::vector<Index> indexes
)
    : dataPath_(std::move(dataPath)),
      index_(std::move(index)),
      writer_(std::move(indexes)) {
}

File Store::get(
    std::uint16_t fileId
) const {
    return reader_.readFile(
        dataPath_,
        index_,
        fileId
    );
}

std::optional<FileEntry> Store::find(
    std::uint16_t fileId
) const {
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
    return IndexReader(index_).entryCount();
}

std::uint16_t Store::create(
    FileData data,
    FileIdAllocationPolicy policy
) {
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
    writer_.updateFile(
        dataPath_,
        index_,
        fileId,
        std::move(data)
    );
}

}
