#pragma once

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include "File.h"
#include "binary/ByteRange.h"

namespace eld::cache {

struct SectorExtent {
    std::uint32_t sectorId;
    std::uint16_t chunkId;

    binary::ByteRange storedRange;
    std::uint64_t physicalOffset;
};

struct FileProvenance {
    IndexId indexId;
    std::uint16_t fileId;

    binary::ByteRange indexEntry;
    std::size_t storedSize;
    std::vector<SectorExtent> sectors;
};

inline FileProvenance describeFile(
    IndexId indexId,
    const File& file
) {
    FileProvenance result{
        indexId,
        file.id(),
        {
            std::size_t(file.id()) * IndexEntry::TotalSize,
            IndexEntry::TotalSize
        },
        file.entry().size,
        {}
    };

    auto sectorId = file.entry().firstSector;
    std::size_t offset = 0;
    std::size_t chunk = 0;

    for (const auto& sector : file.payload().sectors()) {
        if (sectorId == 0 ||
            offset >= result.storedSize ||
            sector.header.fileId != file.id() ||
            sector.header.indexId != indexId ||
            sector.header.chunkId != chunk)
            throw std::logic_error("Invalid provenance sector chain");

        const auto size = std::min(
            result.storedSize-offset,
            Sector::DataSize);

        result.sectors.push_back({
            sectorId,
            sector.header.chunkId,
            {offset,size},
            std::uint64_t(sectorId)*Sector::TotalSize
                + Sector::HeaderSize
        });

        offset += size;
        sectorId = sector.header.nextSector;
        ++chunk;
    }

    if (offset != result.storedSize || sectorId != 0)
        throw std::logic_error("Incomplete provenance sector chain");

    return result;
}

} // namespace eld::cache
