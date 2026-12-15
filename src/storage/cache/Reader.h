#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <istream>
#include <optional>
#include <vector>

#include "File.h"
#include "Index.h"
#include "Payload.h"
#include "Sector.h"

namespace eld::cache {

class Reader {
public:
    File readFile(
        const std::filesystem::path& dataPath,
        const Index& index,
        std::uint16_t fileId
    ) const;

    std::optional<IndexEntry> findEntry(
        const Index& index,
        std::uint16_t fileId
    ) const;

private:
    friend class Writer;

    Payload readPayload(
        const std::filesystem::path& dataPath,
        const Index& index,
        std::uint16_t fileId,
        const IndexEntry& entry
    ) const;

    std::uint32_t readSectors(
        std::istream& dataStream,
        const Index& index,
        std::uint16_t fileId,
        const IndexEntry& entry,
        std::vector<Sector>* sectors
    ) const;

    // A zero-byte request reads only the sector header.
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
