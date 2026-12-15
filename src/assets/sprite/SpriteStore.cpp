#include "sprite/SpriteStore.h"

#include <numeric>
#include <utility>

#include "archive/ArchiveReader.h"

namespace eld::sprite {
namespace {

std::vector<std::uint16_t> frameIds(std::size_t count) {
    std::vector<std::uint16_t> ids(count);
    std::iota(ids.begin(), ids.end(), 0);
    return ids;
}

}

SpriteStore::SpriteStore(const eld::cache::Cache& cache, SpriteArchive archive)
    : archive_(eld::archive::ArchiveReader{}.read(cache.open(eld::cache::IndexId::Config),
                                                 static_cast<std::uint16_t>(archive))) {}

const std::shared_ptr<const texture::NativeImage>& SpriteStore::image(const eld::archive::ArchiveFile& file) const {
    if (const auto found = images_.find(file.id); found != images_.end()) {
        return found->second;
    }
    auto decoded = decoder_.decode(file.payload, archive_.get("index.dat").payload);
    return images_.emplace(file.id, std::make_shared<const texture::NativeImage>(std::move(decoded))).first->second;
}

const texture::NativeImage& SpriteStore::data(std::string_view groupName) const {
    return *image(archive_.get(groupName));
}

const texture::NativeImage& SpriteStore::data(std::uint16_t fileId) const {
    return *image(archive_.get(fileId));
}

std::optional<SpriteResource> SpriteStore::find(std::string_view groupName, std::uint16_t frameId) const {
    if (!contains(groupName, frameId)) {
        return std::nullopt;
    }
    return SpriteResource{std::string(groupName), frameId, image(archive_.get(groupName))};
}

std::optional<SpriteResource> SpriteStore::find(std::uint16_t fileId, std::uint16_t frameId) const {
    if (!contains(fileId, frameId)) {
        return std::nullopt;
    }
    return SpriteResource{"file-" + std::to_string(fileId), frameId, image(archive_.get(fileId))};
}

std::size_t SpriteStore::countFrames(const eld::archive::ArchiveFile* file) const {
    return file && archive_.contains("index.dat") ? image(*file)->frames.size() : 0;
}

std::size_t SpriteStore::countFrames(std::string_view groupName) const {
    return countFrames(archive_.find(groupName));
}

std::size_t SpriteStore::countFrames(std::uint16_t fileId) const {
    return countFrames(archive_.find(fileId));
}

bool SpriteStore::contains(std::string_view groupName, std::uint16_t frameId) const {
    return frameId < countFrames(groupName);
}

bool SpriteStore::contains(std::uint16_t fileId, std::uint16_t frameId) const {
    return frameId < countFrames(fileId);
}

std::vector<std::uint16_t> SpriteStore::listFrameIds(std::string_view groupName) const {
    return frameIds(countFrames(groupName));
}

std::vector<std::uint16_t> SpriteStore::listFrameIds(std::uint16_t fileId) const {
    return frameIds(countFrames(fileId));
}

}
