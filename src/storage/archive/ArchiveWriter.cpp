#include "ArchiveWriter.h"

#include <algorithm>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

#include "Archive.h"
#include "ArchiveFormat.h"
#include "binary/ByteWriter.h"
#include "binary/Compression.h"

namespace eld::archive {
namespace {

using Bytes = std::vector<std::uint8_t>;
using eld::binary::ByteWriter;
using eld::binary::CompressionType;

void requireMemberSize(std::size_t size) {
    if (size > format::MaxSize) {
        throw std::length_error("Archive member exceeds the 24-bit size limit");
    }
}

Bytes compressNativeBzip2(const Bytes& bytes, const std::string& section, bool allowFramed = false) {
    auto compressed = eld::binary::compress(bytes, CompressionType::Bzip2);
    if (compressed.size() < format::Bzip2Prefix.size() ||
        !std::equal(format::Bzip2Prefix.begin(), format::Bzip2Prefix.end(), compressed.begin())) {
        throw std::runtime_error(section + " did not produce a BZh1 stream");
    }
    if (compressed.size() - format::Bzip2Prefix.size() == bytes.size()) {
        if (allowFramed) {
            return compressed;
        }
        throw std::runtime_error(
            section + " Bzip2 size equals its raw size, which signals uncompressed data"
        );
    }
    compressed.erase(compressed.begin(), compressed.begin() + format::Bzip2Prefix.size());
    return compressed;
}

}

ArchiveWriter::ArchiveWriter(std::vector<ArchiveMember> members)
    : members_(std::move(members)) {
    if (members_.size() > format::MaxFileCount) {
        throw std::length_error("Archive exceeds the 16-bit member count limit");
    }
    for (const ArchiveMember& member : members_) {
        requireMemberSize(member.payload.size());
    }
}

ArchiveWriter::ArchiveWriter(const Archive& archive) {
    if (archive.count() > format::MaxFileCount) {
        throw std::length_error("Archive exceeds the 16-bit member count limit");
    }
    members_.reserve(archive.count());
    for (const ArchiveFile& file : archive.list()) {
        if (file.id != members_.size()) {
            throw std::invalid_argument("Archive member ID does not match its table position");
        }
        add({file.nameHash, file.payload});
    }
}

std::uint16_t ArchiveWriter::add(ArchiveMember member) {
    if (members_.size() == format::MaxFileCount) {
        throw std::length_error("Archive exceeds the 16-bit member count limit");
    }
    requireMemberSize(member.payload.size());
    const auto id = static_cast<std::uint16_t>(members_.size());
    members_.push_back(std::move(member));
    return id;
}

void ArchiveWriter::replace(std::size_t id, Bytes payload) {
    auto& member = members_.at(id);
    requireMemberSize(payload.size());
    member.payload = std::move(payload);
}

void ArchiveWriter::remove(std::size_t id) {
    if (id >= members_.size()) {
        throw std::out_of_range("Archive member ID is outside the file table");
    }
    members_.erase(members_.begin() + id);
}

Bytes ArchiveWriter::serialize(ArchiveCompression compression) const {
    return serializeArchive(compression, nullptr, ArchiveReplacementCompression::None);
}

Bytes ArchiveWriter::serializePreservingMembers(
    const Archive& original, ArchiveReplacementCompression replacements
) const {
    const auto compression = original.header().compressed()
        ? ArchiveCompression::WholeBzip2 : ArchiveCompression::None;
    return serializeArchive(compression, &original, replacements);
}

Bytes ArchiveWriter::serializeArchive(
    ArchiveCompression compression, const Archive* original, ArchiveReplacementCompression replacements
) const {
    constexpr auto MaxStoredBodySize = format::MaxSize - format::HeaderSize;
    if (compression != ArchiveCompression::None &&
        compression != ArchiveCompression::WholeBzip2 &&
        compression != ArchiveCompression::MemberBzip2) {
        throw std::invalid_argument("Unsupported archive compression mode");
    }

    const bool compressBody = compression == ArchiveCompression::WholeBzip2;
    const bool compressMembers = compression == ArchiveCompression::MemberBzip2;
    const bool preserveReplacementCompression = replacements == ArchiveReplacementCompression::Preserve;
    const auto bodyLimit = compressBody ? format::MaxSize : MaxStoredBodySize;

    ByteWriter body;
    body.resize(format::FileCountSize + members_.size() * format::TableEntrySize);
    body.setU16(0, static_cast<std::uint16_t>(members_.size()));
    std::size_t tableOffset = format::FileCountSize;
    for (std::size_t id = 0; id < members_.size(); ++id) {
        const ArchiveMember& member = members_[id];
        Bytes compressed;
        std::span<const std::uint8_t> stored = member.payload;
        if (compressMembers) {
            compressed = compressNativeBzip2(
                member.payload, "Archive member " + std::to_string(id)
            );
            stored = compressed;
        } else if (member.compressMember) {
            compressed = compressNativeBzip2(member.payload, "Archive member " + std::to_string(id), true);
            stored = compressed;
        } else if (original && id < original->count()) {
            const auto& previous = original->list()[id];
            if (previous.compressed() && previous.nameHash == member.nameHash) {
                if (previous.payload == member.payload) {
                    const auto originalBody = std::span(original->payload());
                    if (previous.data.offset > originalBody.size() ||
                        previous.data.size > originalBody.size() - previous.data.offset) {
                        throw std::invalid_argument("Original archive member lies outside the body");
                    }
                    stored = originalBody.subspan(previous.data.offset, previous.data.size);
                } else if (preserveReplacementCompression) {
                    compressed = compressNativeBzip2(member.payload, "Archive member " + std::to_string(id), true);
                    stored = compressed;
                }
            }
        }

        if (stored.size() > bodyLimit - body.size()) {
            throw std::length_error("Archive body exceeds the native size limit");
        }

        body.setU32(tableOffset, member.nameHash);
        body.setU24(tableOffset + 4, static_cast<std::uint32_t>(member.payload.size()));
        body.setU24(tableOffset + 7, static_cast<std::uint32_t>(stored.size()));
        tableOffset += format::TableEntrySize;
        body.writeBytes(stored);
    }

    auto storedBody = compressBody
        ? compressNativeBzip2(body.data(), "Archive body", preserveReplacementCompression)
        : body.takeData();
    if (storedBody.size() > MaxStoredBodySize) {
        throw std::length_error("Stored archive exceeds the 24-bit cache file size limit");
    }

    // For an archive compressed per member, the header describes the body
    // containing those streams. The decoded member sizes live in the table.
    const auto decodedBodySize = compressBody ? body.size() : storedBody.size();
    ByteWriter output(format::HeaderSize + storedBody.size());
    output.writeU24(static_cast<std::uint32_t>(decodedBodySize));
    output.writeU24(static_cast<std::uint32_t>(storedBody.size()));
    output.writeBytes(storedBody);
    return output.takeData();
}

}
