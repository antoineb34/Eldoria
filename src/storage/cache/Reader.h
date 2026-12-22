#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <istream>
#include <optional>

#include "File.h"
#include "Index.h"
#include "Payload.h"
#include "Sector.h"

namespace eld::cache {

class Reader {
    friend class Store;
    friend class Writer;
    friend class IntegrityCheck;

    Reader() = default;

    File readFile(
        const std::filesystem::path& dataPath,
        const Index& index,
        std::uint16_t fileId
    ) const;

    std::optional<IndexEntry> findEntry(
        const Index& index,
        std::uint16_t fileId
    ) const;

    Payload readPayload(
        std::istream& dataStream,
        const Index& index,
        std::uint16_t fileId,
        const IndexEntry& entry
    ) const;

    Sector readSector(
        std::istream& dataStream,
        std::uint32_t sectorId,
        std::size_t requiredDataBytes
    ) const;

    eld::binary::CompressionType
    readCompressionType(
        const Payload& payload,
        std::uint32_t fileSize
    ) const;
};

}
