#include "ArchiveParser.h"

#include <cstddef>
#include <string>
#include <utility>

#include <bzlib.h>

#include "ArchiveFormat.h"
#include "binary/ByteReader.h"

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

// The native output size bounds each decode. The shared binary API currently
// offers no output bound and can stall when a stream runs out of input.
Bytes decodeBzip2(
    std::span<const std::uint8_t> stored,
    std::uint32_t expectedSize,
    const std::string& section
) {
    Bytes framed;
    if (stored.size() < format::Bzip2Prefix.size() ||
        stored[0] != 'B' || stored[1] != 'Z' || stored[2] != 'h' ||
        stored[3] < '1' || stored[3] > '9') {
        framed.reserve(format::Bzip2Prefix.size() + stored.size());
        framed.insert(framed.end(), format::Bzip2Prefix.begin(), format::Bzip2Prefix.end());
        framed.insert(framed.end(), stored.begin(), stored.end());
        stored = framed;
    }

    // One extra byte lets the decoder finish the stream and check the CRC
    // when it produces exactly the declared number of bytes.
    Bytes decoded(static_cast<std::size_t>(expectedSize) + 1);
    bz_stream stream{};
    stream.next_in = const_cast<char*>(reinterpret_cast<const char*>(stored.data()));
    stream.avail_in = static_cast<unsigned int>(stored.size());
    stream.next_out = reinterpret_cast<char*>(decoded.data());
    stream.avail_out = static_cast<unsigned int>(decoded.size());

    if (BZ2_bzDecompressInit(&stream, 0, 0) != BZ_OK) {
        throw ArchiveParseError(
            ArchiveParseErrorKind::Decompression,
            section + " could not initialize Bzip2 decompression"
        );
    }
    const int result = BZ2_bzDecompress(&stream);
    BZ2_bzDecompressEnd(&stream);

    if (stream.avail_out == 0 && (result == BZ_OK || result == BZ_STREAM_END)) {
        throw ArchiveParseError(
            ArchiveParseErrorKind::PayloadSize,
            section + " expands beyond its declared size of " + std::to_string(expectedSize)
        );
    }
    if (result != BZ_STREAM_END) {
        throw ArchiveParseError(
            ArchiveParseErrorKind::Decompression,
            section + " has an invalid or truncated Bzip2 stream"
        );
    }
    if (stream.avail_in != 0) {
        throw ArchiveParseError(
            ArchiveParseErrorKind::PayloadSize,
            section + " has bytes after the end of its Bzip2 stream"
        );
    }
    const auto actualSize = decoded.size() - stream.avail_out;
    requireSize(actualSize, expectedSize, section + " decoded");
    decoded.resize(actualSize);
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
