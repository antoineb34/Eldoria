#include "image/texture/TextureStore.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>

#include "archive/ArchiveHashes.h"
#include "archive/ArchiveReader.h"
#include "image/IndexedImageArchive.h"

namespace eld::assets::image {
namespace {

constexpr std::uint16_t ArchiveId = 6;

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

std::shared_ptr<const IndexedImage> TextureStore::read(TextureId id) const {
    if (auto image = find(id)) {
        return image;
    }
    throw std::out_of_range("Texture ID does not exist: " + std::to_string(id));
}

std::shared_ptr<const IndexedImage> TextureStore::find(TextureId id) const {
    std::lock_guard lock(mutex_);
    if (const auto found = images_.find(id); found != images_.end()) {
        return found->second;
    }
    const auto& source = archive();
    if (!source.contains(imageName(id))) {
        return {};
    }
    auto image = std::make_shared<const IndexedImage>(decode(source, id));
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

IndexedImage TextureStore::decode(const archive::Archive& source, TextureId id) const {
    try {
        return readIndexedImage(source, source.get(imageName(id)));
    } catch (const std::exception& error) {
        throw std::runtime_error("Failed to decode texture " + std::to_string(id) + ": " + error.what());
    }
}

void TextureStore::refresh() const {
    std::lock_guard lock(mutex_);
    auto fresh = archive::ArchiveReader{}.read(config_, ArchiveId);
    if (!archive_ || fresh.payload() != archive_->payload()) {
        images_.clear();
        archive_.emplace(std::move(fresh));
    }
}

TextureId TextureStore::create(const IndexedImage& image) {
    return write(std::nullopt, image);
}

void TextureStore::update(TextureId id, const IndexedImage& image, const IndexedImage* expected) {
    write(id, image, expected);
}

TextureId TextureStore::write(std::optional<TextureId> requested, const IndexedImage& image, const IndexedImage* expected) {
    std::lock_guard lock(mutex_);
    const archive::ArchiveReader reader;
    const auto file = config_.get(ArchiveId);
    const auto original = reader.read(file);

    TextureId id = 0;
    std::optional<std::uint16_t> replaceId;
    bool compressNewMember = false;
    if (requested) {
        id = *requested;
        replaceId = original.get(imageName(id)).id;
        if (expected && decode(original, id) != *expected) {
            throw cache::WriteConflict();
        }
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
    auto edit = prepareIndexedImage(original, image, replaceId, archive::hashName(imageName(id)), compressNewMember);

    // Retain decoded identities whose source records and shared index prefix are unchanged.
    const bool sameIndex = archive_ && archive_->get(IndexedImageIndex).payload == original.get(IndexedImageIndex).payload;
    try {
        auto saved = publishIndexedImage(config_, file, std::move(edit), image);
        std::erase_if(images_, [&](const auto& entry) {
            if (!sameIndex || (entry.first == id && *entry.second != image)) {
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
