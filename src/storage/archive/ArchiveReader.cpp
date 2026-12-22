#include "ArchiveReader.h"

#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "ArchiveFormat.h"
#include "binary/ByteReader.h"
#include "binary/Compression.h"
#include "cache/Store.h"

namespace eld::archive {
namespace {

using Bytes = std::vector<std::uint8_t>;
using eld::binary::ByteReader;
using eld::binary::CompressionType;

CompressionType detectWrapper(CompressionType detected, std::span<const std::uint8_t> stored) {
    // Native size fields can resemble outer compression magic.
    if (detected != CompressionType::None && stored.size() >= format::HeaderSize) {
        ByteReader reader(stored);
        reader.skip(3);
        const auto storedSize = reader.readU24();
        if (storedSize == reader.remaining()) {
            return CompressionType::None;
        }
    }
    return detected;
}

void requireSize(std::size_t actual, std::size_t expected, const std::string& section) {
    if (actual != expected) {
        throw ArchiveReadError(
            ArchiveReadErrorKind::PayloadSize,
            section + " size is " + std::to_string(actual) +
                ", expected " + std::to_string(expected)
        );
    }
}

Bytes decodeBzip2(
    std::span<const std::uint8_t> stored,
    std::uint32_t expectedSize,
    const std::string& section
) {
    Bytes decoded;
    try {
        decoded = eld::binary::decompress(
            stored,
            eld::binary::CompressionType::Bzip2,
            expectedSize,
            eld::binary::TrailingDataPolicy::Reject
        );
    }
    catch (const std::length_error& error) {
        throw ArchiveReadError(ArchiveReadErrorKind::PayloadSize, section + ": " + error.what());
    }
    catch (const std::runtime_error& error) {
        throw ArchiveReadError(ArchiveReadErrorKind::Decompression, section + ": " + error.what());
    }

    requireSize(decoded.size(), expectedSize, section + " decoded");
    return decoded;
}

std::vector<ArchiveFile> readFileTable(
    ByteReader& reader,
    std::uint16_t count,
    const ArchiveSection& data
) {
    std::vector<ArchiveFile> files;
    files.reserve(count);
    std::size_t dataOffset = data.offset;

    for (std::uint16_t id = 0; id < count; ++id) {
        ArchiveFile file;
        file.id = id;
        file.tableEntry = {reader.position(), format::TableEntrySize};
        file.nameHash = reader.readU32();
        file.uncompressedSize = reader.readU24();
        file.compressedSize = reader.readU24();

        if (file.compressedSize > data.end() - dataOffset) {
            throw ArchiveReadError(
                ArchiveReadErrorKind::PayloadSize,
                "Archive member " + std::to_string(id) + " declares " +
                    std::to_string(file.compressedSize) + " stored bytes with only " +
                    std::to_string(data.end() - dataOffset) + " remaining"
            );
        }
        file.data = {dataOffset, file.compressedSize};
        dataOffset = file.data.end();
        files.push_back(std::move(file));
    }

    if (dataOffset != data.end()) {
        throw ArchiveReadError(
            ArchiveReadErrorKind::PayloadSize,
            "Archive contains " + std::to_string(data.end() - dataOffset) +
                " unclaimed member bytes"
        );
    }
    return files;
}

}

ArchiveReadError::ArchiveReadError(ArchiveReadErrorKind kind, const std::string& message)
    : std::runtime_error(message),
      kind_(kind) {
}

ArchiveReadErrorKind ArchiveReadError::kind() const noexcept {
    return kind_;
}

Archive ArchiveReader::read(
    std::span<const std::uint8_t> bytes
) const {
    return read(bytes, std::numeric_limits<std::size_t>::max());
}

Archive ArchiveReader::read(
    std::span<const std::uint8_t> bytes,
    std::size_t maxDecodedMemberBytes
) const {
    ByteReader input(bytes);
    if (!input.canRead(format::HeaderSize)) {
        throw ArchiveReadError(ArchiveReadErrorKind::Header, "Truncated archive header");
    }

    const ArchiveHeader header{input.readU24(), input.readU24()};
    requireSize(input.remaining(), header.compressedSize, "Archive stored body");
    const auto storedBody = input.readSpan(header.compressedSize);
    auto body = header.compressed()
        ? decodeBzip2(storedBody, header.uncompressedSize, "Archive body")
        : Bytes(storedBody.begin(), storedBody.end());

    ByteReader reader(body);
    if (!reader.canRead(format::FileCountSize)) {
        throw ArchiveReadError(ArchiveReadErrorKind::FileTable, "Missing archive member count");
    }

    const auto count = reader.readU16();
    const auto tableSize = static_cast<std::size_t>(count) * format::TableEntrySize;
    if (!reader.canRead(tableSize)) {
        throw ArchiveReadError(
            ArchiveReadErrorKind::FileTable,
            "Archive table for " + std::to_string(count) + " members needs " +
                std::to_string(tableSize) + " bytes, with only " +
                std::to_string(reader.remaining()) + " available"
        );
    }

    const ArchiveSections sections{
        .fileCount = {0, format::FileCountSize},
        .fileTable = {reader.position(), tableSize},
        .fileData = {reader.position() + tableSize, reader.remaining() - tableSize}
    };
    auto files = readFileTable(reader, count, sections.fileData);
    for (const auto& file : files) {
        if (file.uncompressedSize > maxDecodedMemberBytes) {
            throw ArchiveReadError(ArchiveReadErrorKind::PayloadSize,
                                   "Decoded archive members exceed the requested limit");
        }
        maxDecodedMemberBytes -= file.uncompressedSize;
    }
    for (ArchiveFile& file : files) {
        const auto memberBytes = reader.readSpan(file.data.size);
        if (file.compressed()) {
            file.payload = decodeBzip2(
                memberBytes, file.uncompressedSize, "Archive member " + std::to_string(file.id)
            );
        }
        else {
            file.payload.assign(memberBytes.begin(), memberBytes.end());
        }
    }

    Archive archive(std::move(body), header, sections, std::move(files));
    archive.releaseDuplicatedPayload();
    return archive;
}

Archive ArchiveReader::read(
    const eld::cache::Store& store,
    std::uint16_t archiveId
) const {
    return read(store.get(archiveId));
}

CompressionType ArchiveReader::wrapperCompression(const cache::File& file) const {
    const auto detected = file.compression();
    if (detected == CompressionType::None) {
        return detected;
    }
    return detectWrapper(detected, file.storedBytes());
}

Archive ArchiveReader::read(const eld::cache::File& file) const {
    try {
        const auto bytes = file.storedBytes();
        if (detectWrapper(file.compression(), bytes) == CompressionType::None) {
            return read(bytes);
        }
        return read(file.decodedBytes());
    }
    catch (const ArchiveReadError& error) {
        throw ArchiveReadError(
            error.kind(), "Archive " + std::to_string(file.id()) + ": " + error.what()
        );
    }
}

}
