#include "IndexReader.h"

#include <array>
#include <limits>
#include <stdexcept>
#include <string>

#include "binary/ByteReader.h"

namespace eld::cache {

IndexReader::IndexReader(
    const Index& index
)
    : index_(index),
      stream_(index.path, std::ios::binary | std::ios::ate) {
    if (!stream_.is_open()) {
        throw std::runtime_error(
            "Failed to open cache index: " + index_.path.string()
        );
    }

    constexpr auto entrySize =
        static_cast<std::streamoff>(IndexEntry::TotalSize);
    constexpr std::streamoff maximumEntryCount =
        std::streamoff{std::numeric_limits<std::uint16_t>::max()} + 1;
    const std::streamoff size = stream_.tellg();
    if (size < 0) {
        throw std::runtime_error(
            "Failed to determine cache index size: " + index_.path.string()
        );
    }

    if (size % entrySize != 0) {
        throw std::runtime_error(
            "Cache index has a truncated entry: " + index_.path.string()
        );
    }

    if (size / entrySize > maximumEntryCount) {
        throw std::runtime_error(
            "Cache index contains unsupported file IDs: " + index_.path.string()
        );
    }

    entryCount_ = static_cast<std::size_t>(size / entrySize);
    nextFileId_ = entryCount_;
}

std::size_t IndexReader::entryCount() const {
    return entryCount_;
}

std::optional<IndexEntry> IndexReader::find(
    std::uint16_t fileId
) {
    if (fileId >= entryCount_) {
        return std::nullopt;
    }

    if (fileId != nextFileId_) {
        const std::size_t offset =
            std::size_t{fileId} * IndexEntry::TotalSize;
        stream_.seekg(static_cast<std::streamoff>(offset));
        if (!stream_) {
            throw std::runtime_error(
                "Failed to seek to cache index entry " + std::to_string(fileId) +
                ": " + index_.path.string()
            );
        }
    }

    std::array<std::uint8_t, IndexEntry::TotalSize> bytes{};
    if (!stream_.read(
        reinterpret_cast<char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size())
    )) {
        throw std::runtime_error(
            "Failed to read complete cache index entry " + std::to_string(fileId) +
            ": " + index_.path.string()
        );
    }
    nextFileId_ = std::size_t{fileId} + 1;

    eld::binary::ByteReader reader(bytes);
    const IndexEntry entry{
        .size = reader.readU24(),
        .firstSector = reader.readU24()
    };

    const bool hasPayload = entry.size != 0;
    if (hasPayload != (entry.firstSector != 0)) {
        throw std::runtime_error(
            "Cache index entry " + std::to_string(fileId) +
            " has inconsistent size and first sector: " + index_.path.string()
        );
    }

    if (!hasPayload) {
        return std::nullopt;
    }

    return entry;
}

}
