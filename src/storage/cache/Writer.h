#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

#include "File.h"
#include "Index.h"
#include "Sector.h"

namespace eld::cache {

enum class FileIdAllocationPolicy : std::uint8_t {
    Reuse,
    Append
};

class Writer {
public:
    Writer() = default;

    std::uint16_t createFile(
        const std::filesystem::path& dataPath,
        const Index& index,
        FileData data,
        FileIdAllocationPolicy policy = FileIdAllocationPolicy::Reuse
    ) const;

    void updateFile(
        const std::filesystem::path& dataPath,
        const Index& index,
        std::uint16_t fileId,
        FileData data
    ) const;

private:
    friend class Store;

    explicit Writer(
        std::shared_ptr<const std::vector<Index>> indexes
    );

    void writeFile(
        const std::filesystem::path& dataPath,
        const Index& index,
        std::uint16_t fileId,
        const std::vector<std::uint8_t>& bytes
    ) const;

    std::vector<std::uint8_t> prepareBytes(
        FileData data
    ) const;

    std::uint16_t selectFileId(
        const Index& index,
        FileIdAllocationPolicy policy
    ) const;

    void writeEntry(
        const Index& index,
        std::uint16_t fileId,
        const IndexEntry& entry
    ) const;

    std::vector<std::uint32_t> allocateSectors(
        std::fstream& dataStream,
        const Index& index,
        std::size_t sectorCount
    ) const;

    void validatePartialSector(
        std::istream& dataStream,
        const Index& index,
        std::uint32_t sectorId
    ) const;

    const Index& findSectorOwner(
        const Index& index,
        IndexId ownerId
    ) const;

    void writePayload(
        std::fstream& dataStream,
        IndexId indexId,
        std::uint16_t fileId,
        const std::vector<std::uint32_t>& sectorIds,
        const std::vector<std::uint8_t>& bytes
    ) const;

    void writeSector(
        std::fstream& dataStream,
        std::uint32_t sectorId,
        const Sector& sector
    ) const;

private:
    std::shared_ptr<const std::vector<Index>> indexes_;
};

}
