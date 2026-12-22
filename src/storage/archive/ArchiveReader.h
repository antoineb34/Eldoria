#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>

#include "Archive.h"
#include "binary/Compression.h"

namespace eld::cache {
class Store;
class File;
}

namespace eld::archive {

enum class ArchiveReadErrorKind {
    Header,
    FileTable,
    PayloadSize,
    Decompression
};

class ArchiveReadError : public std::runtime_error {
public:
    ArchiveReadError(ArchiveReadErrorKind kind, const std::string& message);

    ArchiveReadErrorKind kind() const noexcept;

private:
    ArchiveReadErrorKind kind_;
};

class ArchiveReader {
public:
    binary::CompressionType wrapperCompression(const cache::File& file) const;
    Archive read(const eld::cache::File& file) const;
    Archive read(
        std::span<const std::uint8_t> bytes
    ) const;

    // Reject excess aggregate member bytes before expanding any member.
    Archive read(
        std::span<const std::uint8_t> bytes,
        std::size_t maxDecodedMemberBytes
    ) const;

    Archive read(
        const eld::cache::Store& store,
        std::uint16_t archiveId
    ) const;
};

}
