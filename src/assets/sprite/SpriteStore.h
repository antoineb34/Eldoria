#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "archive/Archive.h"
#include "cache/Cache.h"
#include "sprite/SpriteResource.h"
#include "texture/ImageDecoder.h"

namespace eld::sprite {

enum class SpriteArchive : std::uint16_t {
    Title = 1,
    Media = 4
};

class SpriteStore {
public:
    SpriteStore(const eld::cache::Cache& cache, SpriteArchive archive);

    const texture::NativeImage& data(std::string_view groupName) const;
    const texture::NativeImage& data(std::uint16_t fileId) const;

    std::optional<SpriteResource> find(std::string_view groupName, std::uint16_t frameId = 0) const;
    std::optional<SpriteResource> find(std::uint16_t fileId, std::uint16_t frameId = 0) const;

    bool contains(std::string_view groupName, std::uint16_t frameId = 0) const;
    bool contains(std::uint16_t fileId, std::uint16_t frameId = 0) const;

    std::vector<std::uint16_t> listFrameIds(std::string_view groupName) const;
    std::vector<std::uint16_t> listFrameIds(std::uint16_t fileId) const;
    std::size_t countFrames(std::string_view groupName) const;
    std::size_t countFrames(std::uint16_t fileId) const;

private:
    const std::shared_ptr<const texture::NativeImage>& image(const eld::archive::ArchiveFile& file) const;
    std::size_t countFrames(const eld::archive::ArchiveFile* file) const;

    eld::archive::Archive archive_;
    texture::ImageDecoder decoder_;
    mutable std::map<std::uint16_t, std::shared_ptr<const texture::NativeImage>> images_;
};

}
