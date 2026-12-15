#include "texture/TextureStore.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>

#include "archive/ArchiveHashes.h"
#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"
#include "binary/ByteReader.h"
#include "binary/ByteWriter.h"

namespace eld::texture {
namespace {

constexpr std::uint16_t ArchiveId = 6;
constexpr auto IndexName = "index.dat";
constexpr auto MaxOffset = std::numeric_limits<std::uint16_t>::max();

std::string imageName(TextureId id) {
    return std::to_string(id) + ".dat";
}

std::vector<TextureId> imageIds(const archive::Archive& source) {
    std::unordered_set<std::uint32_t> hashes;
    for (const auto& file : source.list()) {
        hashes.insert(file.nameHash);
    }
    std::vector<TextureId> ids;
    for (std::uint32_t id = 0; id <= std::numeric_limits<TextureId>::max(); ++id) {
        if (hashes.contains(archive::hashName(imageName(static_cast<TextureId>(id))))) {
            ids.push_back(static_cast<TextureId>(id));
        }
    }
    return ids;
}

binary::CompressionType cacheWrapper(const cache::File& file) {
    const auto compression = file.compression();
    // Native archive sizes can also match a cache compression signature.
    if (compression != binary::CompressionType::None) {
        try {
            archive::ArchiveReader{}.read(file.storedBytes());
        } catch (const archive::ArchiveReadError&) {
            return compression;
        }
    }
    return binary::CompressionType::None;
}

}

TextureStore::TextureStore(const cache::Cache& cache) : config_(cache.open(cache::IndexId::Config)) {
    archive();
}

const archive::Archive& TextureStore::archive() const {
    if (!archive_) {
        archive_.emplace(archive::ArchiveReader{}.read(config_, ArchiveId));
    }
    return *archive_;
}

std::shared_ptr<const NativeImage> TextureStore::get(TextureId id) const {
    if (auto image = find(id)) {
        return image;
    }
    throw std::out_of_range("Texture ID does not exist: " + std::to_string(id));
}

std::shared_ptr<const NativeImage> TextureStore::find(TextureId id) const {
    std::lock_guard lock(mutex_);
    if (const auto found = images_.find(id); found != images_.end()) {
        return found->second;
    }
    const auto& source = archive();
    if (!source.contains(imageName(id))) {
        return {};
    }
    auto image = std::make_shared<const NativeImage>(decode(source, id));
    return images_.emplace(id, std::move(image)).first->second;
}

std::vector<TextureId> TextureStore::listIds() const {
    std::lock_guard lock(mutex_);
    return imageIds(archive());
}

bool TextureStore::contains(TextureId id) const {
    std::lock_guard lock(mutex_);
    return archive().contains(imageName(id));
}

std::size_t TextureStore::count() const {
    return listIds().size();
}

NativeImage TextureStore::decode(const archive::Archive& source, TextureId id) const {
    try {
        return decoder_.decode(source.get(imageName(id)).payload, source.get(IndexName).payload);
    } catch (const std::exception& error) {
        throw std::runtime_error("Failed to decode texture " + std::to_string(id) + ": " + error.what());
    }
}

TextureId TextureStore::create(const NativeImage& image) {
    return write(std::nullopt, image);
}

void TextureStore::update(TextureId id, const NativeImage& image) {
    write(id, image);
}

TextureId TextureStore::write(std::optional<TextureId> requested, const NativeImage& image) {
    auto encoded = encoder_.encode(image);
    std::lock_guard lock(mutex_);
    const archive::ArchiveReader reader;
    const auto original = reader.read(config_, ArchiveId);

    TextureId id = 0;
    const archive::ArchiveFile* previous = nullptr;
    bool compressNewMember = false;
    if (requested) {
        id = *requested;
        previous = &original.get(imageName(id));
        decode(original, id);
    } else {
        const auto ids = imageIds(original);
        if (!ids.empty()) {
            if (ids.back() == std::numeric_limits<TextureId>::max()) {
                throw std::length_error("Texture archive has no remaining native IDs");
            }
            id = static_cast<TextureId>(ids.back() + 1);
            compressNewMember = original.get(imageName(ids.back())).compressed();
        }
    }
    const auto& index = original.get(IndexName);
    std::optional<std::uint16_t> reusableOffset;
    if (previous) {
        const auto offset = binary::ByteReader(previous->payload).readU16();
        const auto tail = std::span(index.payload).subspan(offset);
        if (tail.size() >= encoded.index.size() &&
            std::ranges::equal(tail.first(encoded.index.size()), encoded.index)) {
            reusableOffset = offset;
        }
    }

    archive::ArchiveWriter writer(original);
    std::uint16_t offset;
    if (reusableOffset) {
        offset = *reusableOffset;
    } else {
        if (index.payload.size() > MaxOffset || encoded.index.size() > MaxNativeImageMemberSize - index.payload.size()) {
            throw std::length_error("Texture archive index has no addressable space for new image metadata");
        }
        offset = static_cast<std::uint16_t>(index.payload.size());
        binary::ByteWriter nextIndex(index.payload);
        nextIndex.writeBytes(encoded.index);
        writer.replace(index.id, nextIndex.takeData());
    }
    binary::ByteWriter data(encoded.data.size());
    data.writeU16(offset);
    data.writeBytes(std::span(encoded.data).subspan(2));
    if (previous) {
        writer.replace(previous->id, data.takeData());
    } else {
        writer.add({archive::hashName(imageName(id)), data.takeData(), compressNewMember});
    }

    auto bytes = writer.serializePreservingMembers(original, archive::ArchiveReplacementCompression::Preserve);
    const auto candidate = reader.read(bytes);
    const auto expected = decode(candidate, id);
    if (expected != image) {
        throw std::runtime_error("Candidate texture differs from authored image");
    }
    const auto compression = cacheWrapper(config_.get(ArchiveId));

    // Retain decoded identities whose source records and shared index prefix are unchanged.
    const bool sameIndex = archive_ && archive_->get(IndexName).payload == index.payload;
    try {
        config_.update(ArchiveId, {std::move(bytes), compression});
        auto saved = reader.read(config_, ArchiveId);
        if (decode(saved, id) != expected) {
            throw std::runtime_error("Published texture differs from validated image");
        }
        std::erase_if(images_, [&](const auto& entry) {
            if (!sameIndex || (entry.first == id && *entry.second != expected)) {
                return true;
            }
            const auto name = imageName(entry.first);
            const auto* before = archive_->find(name);
            const auto* latest = original.find(name);
            return !before || !latest || before->payload != latest->payload;
        });
        archive_.emplace(std::move(saved));
    } catch (...) {
        images_.clear();
        archive_.reset();
        throw;
    }
    return id;
}

}
