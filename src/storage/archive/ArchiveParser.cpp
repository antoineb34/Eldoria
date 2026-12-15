#include "ArchiveParser.h"

#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>

#include "ArchiveFormat.h"
#include "binary/ByteReader.h"
#include "binary/Compression.h"

namespace eld::archive {
namespace {

using Bytes = std::vector<std::uint8_t>;
using eld::binary::ByteReader;

void requireSize(std::size_t actual, std::size_t expected, const std::string& section) {
    if (actual != expected) {
        throw ArchiveParseError(
            ArchiveParseErrorKind::PayloadSize,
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
        throw ArchiveParseError(ArchiveParseErrorKind::PayloadSize, section + ": " + error.what());
    }
    catch (const std::runtime_error& error) {
        throw ArchiveParseError(ArchiveParseErrorKind::Decompression, section + ": " + error.what());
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
            throw ArchiveParseError(
                ArchiveParseErrorKind::PayloadSize,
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
        throw ArchiveParseError(
            ArchiveParseErrorKind::PayloadSize,
            "Archive contains " + std::to_string(data.end() - dataOffset) +
                " unclaimed member bytes"
        );
    }
    return files;
}

}

ArchiveParseError::ArchiveParseError(ArchiveParseErrorKind kind, const std::string& message)
    : std::runtime_error(message),
      kind_(kind) {
}

ArchiveParseErrorKind ArchiveParseError::kind() const noexcept {
    return kind_;
}

std::optional<Archive> ArchiveParser::parse(
    const std::vector<std::uint8_t>& cacheFilePayload
) const {
    try {
        return parseOrThrow(cacheFilePayload);
    }
    catch (const ArchiveParseError&) {
        return std::nullopt;
    }
}

Archive ArchiveParser::parseOrThrow(
    std::span<const std::uint8_t> cacheFilePayload
) const {
    ByteReader input(cacheFilePayload);
    if (!input.canRead(format::HeaderSize)) {
        throw ArchiveParseError(ArchiveParseErrorKind::Header, "Truncated archive header");
    }

    const ArchiveHeader header{input.readU24(), input.readU24()};
    requireSize(input.remaining(), header.compressedSize, "Archive stored body");
    const auto storedBody = input.readSpan(header.compressedSize);
    auto body = header.compressed()
        ? decodeBzip2(storedBody, header.uncompressedSize, "Archive body")
        : Bytes(storedBody.begin(), storedBody.end());

    ByteReader reader(body);
    if (!reader.canRead(format::FileCountSize)) {
        throw ArchiveParseError(ArchiveParseErrorKind::FileTable, "Missing archive member count");
    }

    const auto count = reader.readU16();
    const auto tableSize = static_cast<std::size_t>(count) * format::TableEntrySize;
    if (!reader.canRead(tableSize)) {
        throw ArchiveParseError(
            ArchiveParseErrorKind::FileTable,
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
    for (ArchiveFile& file : files) {
        const auto bytes = reader.readSpan(file.data.size);
        if (file.compressed()) {
            file.payload = decodeBzip2(
                bytes, file.uncompressedSize, "Archive member " + std::to_string(file.id)
            );
        }
        else {
            file.payload.assign(bytes.begin(), bytes.end());
        }
    }

    Archive archive(std::move(body), header, sections, std::move(files));
    archive.releaseDuplicatedPayload();
    return archive;
}

}
