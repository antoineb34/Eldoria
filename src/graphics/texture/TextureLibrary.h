#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>

#include "TextureBuilder.h"

#include "texture/TextureStore.h"

namespace eld::graphics {

class TextureLibrary {
public:
    explicit TextureLibrary(const eld::texture::TextureStore& store);

    std::shared_ptr<const eld::render::Texture> get(texture::TextureId id);
    std::shared_ptr<const eld::render::Texture> find(texture::TextureId id);
    std::shared_ptr<const eld::render::Texture> create(const eld::texture::NativeImage& data) const;

private:
    struct Entry {
        std::weak_ptr<const texture::NativeImage> image;
        std::weak_ptr<const render::Texture> texture;
    };

    const texture::TextureStore& store_;
    TextureBuilder builder_;
    std::mutex mutex_;
    std::unordered_map<texture::TextureId, Entry> textures_;
};

}
