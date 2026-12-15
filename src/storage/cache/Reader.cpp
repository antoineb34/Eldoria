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

    Payload payload =
        readPayload(
            dataPath,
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
    const std::filesystem::path& dataPath,
    const Index& index,
    std::uint16_t fileId,
    const IndexEntry& entry
) const {
    std::ifstream dataStream(
        dataPath,
        std::ios::binary
    );

    if (!dataStream.is_open()) {
        throw std::runtime_error(
            "Failed to open cache data file: " +
            dataPath.string()
        );
    }

    std::vector<Sector> sectors;
    readSectors(dataStream, index, fileId, entry, &sectors);
    return Payload(std::move(sectors));
}

std::uint32_t Reader::readSectors(
    std::istream& dataStream,
    const Index& index,
    std::uint16_t fileId,
    const IndexEntry& entry,
    std::vector<Sector>* sectors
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

    if (sectors != nullptr) {
        sectors->reserve(expectedSectorCount);
    }

    std::uint32_t lastSectorId = 0;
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

        lastSectorId = currentSectorId;
        currentSectorId =
            sector.header.nextSector;

        if (sectors != nullptr) {
            sectors->push_back(std::move(sector));
        }
    }

    if (currentSectorId != 0) {
        throw std::runtime_error(
            "Cache sector chain continues beyond the declared file size"
        );
    }

    return lastSectorId;
}

Sector Reader::readSector(
    std::istream& dataStream,
    std::uint32_t sectorId,
    std::size_t requiredDataBytes
) const {
    if (requiredDataBytes > Sector::DataSize) {
        throw std::invalid_argument(
            "Invalid cache sector payload size"
        );
    }

    const std::streamoff sectorOffset =
        std::streamoff{sectorId} * static_cast<std::streamoff>(Sector::TotalSize);

    dataStream.clear();

    dataStream.seekg(
        sectorOffset,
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
        storedIndexId > 5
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
    const auto& firstSector = payload.getSectors().front();
    const auto prefixSize = std::min<std::size_t>(
        fileSize,
        eld::binary::CompressionHeaderSize
    );
    return eld::binary::getCompressionType(
        std::span<const std::uint8_t>(firstSector.data).first(prefixSize)
    );
}

}
