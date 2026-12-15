#pragma once

#include <cstdint>
#include <vector>

#include "Index.h"
#include "Payload.h"
#include "binary/Compression.h"

namespace eld::cache {

struct FileEntry {
    std::uint16_t fileId;
    IndexEntry indexEntry;
};

struct FileData {
    std::vector<std::uint8_t> bytes;
    eld::binary::CompressionType compressionType;
};

class File {
public:
    File(
        std::uint16_t id,
        IndexEntry entry,
        Payload payload,
        eld::binary::CompressionType compressionType
    );

    std::uint16_t id() const;

    const IndexEntry& entry() const;

    const Payload& payload() const;

    eld::binary::CompressionType
    compression() const;

    std::vector<std::uint8_t> storedBytes() const;
    std::vector<std::uint8_t> decodedBytes() const;

private:
    std::uint16_t id_;

    IndexEntry entry_;

    Payload payload_;

    eld::binary::CompressionType
        compressionType_;
};

}
