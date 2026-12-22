#include "Reader.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <fstream>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include "IndexReader.h"
#include "NativeLayout.h"
#include "binary/ByteReader.h"
#include "binary/Compression.h"

namespace eld::cache {

File Reader::readFile(
    const std::filesystem::path& dataPath,
    const Index& index,
    std::uint16_t fileId
) const {
    IndexReader indexReader(index);
    const std::optional<IndexEntry> entry =
        indexReader.find(fileId);

    if (!entry.has_value()) {
        if (fileId >= indexReader.entryCount()) {
            throw std::out_of_range(
                "Cache index entry lies outside the index file"
            );
        }

        throw std::runtime_error(
            "Cache file does not exist"
        );
    }

    std::ifstream dataStream(dataPath, std::ios::binary);
    if (!dataStream.is_open()) {
        throw std::runtime_error(
            "Failed to open cache data file: " + dataPath.string()
        );
    }

    Payload payload =
        readPayload(
            dataStream,
            index,
            fileId,
            *entry
        );

    const eld::binary::CompressionType compressionType =
        readCompressionType(
            payload,
            entry->size
        );

    return File(
        fileId,
        *entry,
        std::move(payload),
        compressionType
    );
}

std::optional<IndexEntry> Reader::findEntry(
    const Index& index,
    std::uint16_t fileId
) const {
    return IndexReader(index).find(fileId);
}

Payload Reader::readPayload(
    std::istream& dataStream,
    const Index& index,
    std::uint16_t fileId,
    const IndexEntry& entry
) const {
    const std::size_t expectedSectorCount =
        (
            static_cast<std::size_t>(
                entry.size
            ) +
            Sector::DataSize -
            1
        ) /
        Sector::DataSize;

    std::vector<Sector> sectors;

    sectors.reserve(
        expectedSectorCount
    );

    std::uint32_t currentSectorId =
        entry.firstSector;

    for (
        std::size_t expectedChunkId = 0;
        expectedChunkId < expectedSectorCount;
        ++expectedChunkId
    ) {
        if (currentSectorId == 0) {
            throw std::runtime_error(
                "Cache sector chain ended before the complete file was read"
            );
        }

        const std::size_t bytesAlreadyRead =
            expectedChunkId *
            Sector::DataSize;

        const std::size_t remainingBytes =
            static_cast<std::size_t>(
                entry.size
            ) -
            bytesAlreadyRead;

        const std::size_t requiredDataBytes =
            std::min(
                remainingBytes,
                Sector::DataSize
            );

        Sector sector =
            readSector(
                dataStream,
                currentSectorId,
                requiredDataBytes
            );

        if (
            sector.header.fileId !=
            fileId
        ) {
            throw std::runtime_error(
                "Cache sector contains an unexpected file ID"
            );
        }

        if (
            sector.header.chunkId !=
            expectedChunkId
        ) {
            throw std::runtime_error(
                "Cache sector contains an unexpected chunk ID"
            );
        }

        if (
            sector.header.indexId !=
            index.id
        ) {
            throw std::runtime_error(
                "Cache sector belongs to a different index"
            );
        }

        currentSectorId =
            sector.header.nextSector;

        sectors.push_back(
            std::move(sector)
        );
    }

    if (currentSectorId != 0) {
        throw std::runtime_error(
            "Cache sector chain continues beyond the declared file size"
        );
    }

    return Payload(
        std::move(sectors)
    );
}

Sector Reader::readSector(
    std::istream& dataStream,
    std::uint32_t sectorId,
    std::size_t requiredDataBytes
) const {
    // A zero-length read inspects the header without assuming a payload size.
    if (requiredDataBytes > Sector::DataSize) {
        throw std::invalid_argument(
            "Invalid cache sector payload size"
        );
    }

    const std::size_t sectorOffset =
        static_cast<std::size_t>(
            sectorId
        ) *
        Sector::TotalSize;

    dataStream.clear();

    dataStream.seekg(
        static_cast<std::streamoff>(
            sectorOffset
        ),
        std::ios::beg
    );

    if (!dataStream) {
        throw std::out_of_range(
            "Cache sector lies outside the data file"
        );
    }

    std::array<
        std::uint8_t,
        Sector::TotalSize
    > sectorBytes{};

    const std::size_t requiredSectorBytes =
        Sector::HeaderSize +
        requiredDataBytes;

    dataStream.read(
        reinterpret_cast<char*>(
            sectorBytes.data()
        ),
        static_cast<std::streamsize>(
            requiredSectorBytes
        )
    );

    if (
        dataStream.gcount() !=
        static_cast<std::streamsize>(
            requiredSectorBytes
        )
    ) {
        throw std::out_of_range(
            "Cache sector is incomplete"
        );
    }

    eld::binary::ByteReader reader(
        std::span<const std::uint8_t>(
            sectorBytes.data(),
            requiredSectorBytes
        )
    );

    const std::uint16_t fileId =
        reader.readU16();

    const std::uint16_t chunkId =
        reader.readU16();

    const std::uint32_t nextSector =
        reader.readU24();

    const std::uint8_t storedIndexId =
        reader.readU8();

    if (
        storedIndexId == 0 ||
        storedIndexId > NativeLayout::indexes.size()
    ) {
        throw std::runtime_error(
            "Cache sector contains an invalid index ID"
        );
    }

    Sector sector{
        .header = SectorHeader{
            .fileId = fileId,
            .chunkId = chunkId,
            .nextSector = nextSector,
            .indexId = static_cast<IndexId>(
                storedIndexId - 1
            )
        },
        .data = {}
    };

    const std::span<const std::uint8_t> sectorData =
        reader.readSpan(
            requiredDataBytes
        );

    std::copy(
        sectorData.begin(),
        sectorData.end(),
        sector.data.begin()
    );

    return sector;
}

eld::binary::CompressionType
Reader::readCompressionType(
    const Payload& payload,
    std::uint32_t fileSize
) const {
    // readPayload has already validated the complete chain and nonempty size.
    const auto& firstSector = payload.sectors().front();
    const auto prefixSize = std::min<std::size_t>(
        fileSize,
        eld::binary::CompressionHeaderSize
    );
    return eld::binary::getCompressionType(
        std::span<const std::uint8_t>(firstSector.data).first(prefixSize)
    );
}

}
