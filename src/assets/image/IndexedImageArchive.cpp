#include "image/IndexedImageArchive.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"
#include "binary/ByteReader.h"
#include "binary/ByteWriter.h"
#include "image/IndexedImageDecoder.h"
#include "image/IndexedImageEncoder.h"

namespace eld::assets::image {
namespace {

binary::CompressionType cacheWrapper(const cache::File& file) {
    const auto compression = file.compression();
    // A raw archive's size can have the same leading bytes as compression magic.
    if (compression != binary::CompressionType::None) {
        try {
            archive::ArchiveReader{}.read(file.storedBytes());
        } catch (const archive::ArchiveReadError&) {
            return compression;
        }
    }
    return binary::CompressionType::None;
}

void verify(const archive::Archive& source, std::uint16_t memberId, const IndexedImage& expected) {
    if (readIndexedImage(source, source.get(memberId)) != expected) {
        throw std::runtime_error("Indexed image archive readback differs from authored data");
    }
}

}

IndexedImage readIndexedImage(const archive::Archive& source, const archive::ArchiveFile& member) {
    return IndexedImageDecoder{}.decode(member.payload, source.get(IndexedImageIndex).payload);
}

IndexedImageArchiveEdit prepareIndexedImage(const archive::Archive& source, const IndexedImage& image,
                                            std::optional<std::uint16_t> replaceId,
                                            std::uint32_t nameHash, bool compressNewMember) {
    const auto encoded = IndexedImageEncoder{}.encode(image);
    const auto& index = source.get(IndexedImageIndex);
    std::optional<std::uint16_t> reusableOffset;
    if (replaceId) {
        const auto& previous = source.get(*replaceId);
        readIndexedImage(source, previous);
        const auto offset = binary::ByteReader(previous.payload).readU16();
        const auto tail = std::span(index.payload).subspan(offset);
        if (tail.size() >= encoded.index.size() &&
            std::ranges::equal(tail.first(encoded.index.size()), encoded.index)) {
            reusableOffset = offset;
        }
    }

    archive::ArchiveWriter writer(source);
    std::uint16_t offset;
    if (reusableOffset) {
        offset = *reusableOffset;
    } else {
        constexpr auto MaxOffset = std::numeric_limits<std::uint16_t>::max();
        if (index.payload.size() > MaxOffset || encoded.index.size() > MaxIndexedImageMemberSize - index.payload.size()) {
            throw std::length_error("Image archive index has no addressable space for new metadata");
        }
        offset = static_cast<std::uint16_t>(index.payload.size());
        binary::ByteWriter nextIndex(index.payload);
        nextIndex.writeBytes(encoded.index);
        writer.replace(index.id, nextIndex.takeData());
    }

    binary::ByteWriter data(encoded.data.size());
    data.writeU16(offset);
    data.writeBytes(std::span(encoded.data).subspan(2));
    std::uint16_t memberId;
    if (replaceId) {
        memberId = *replaceId;
        writer.replace(memberId, data.takeData());
    } else {
        memberId = writer.add({nameHash, data.takeData(), compressNewMember});
    }

    auto bytes = writer.serializePreservingMembers(source, archive::ArchiveReplacementCompression::Preserve);
    verify(archive::ArchiveReader{}.read(bytes), memberId, image);
    return {memberId, std::move(bytes)};
}

archive::Archive publishIndexedImage(cache::Store& config, std::uint16_t archiveId,
                                     IndexedImageArchiveEdit edit, const IndexedImage& expected) {
    const auto compression = cacheWrapper(config.get(archiveId));
    config.update(archiveId, {std::move(edit.bytes), compression});
    auto archive = archive::ArchiveReader{}.read(config, archiveId);
    verify(archive, edit.memberId, expected);
    return archive;
}

}
