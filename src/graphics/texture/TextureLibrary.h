#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>

#include "TextureBuilder.h"

namespace eld::texture { class TextureStore; }

namespace eld::graphics {

class TextureLibrary {
public:
    explicit TextureLibrary(const eld::texture::TextureStore& store);

    std::shared_ptr<const eld::render::Texture> get(std::uint16_t id);
    std::shared_ptr<const eld::render::Texture> find(std::uint16_t id);
    std::shared_ptr<const eld::render::Texture> create(const eld::texture::NativeImage& data) const;

private:
    const eld::texture::TextureStore& store_;
    TextureBuilder builder_;
    std::mutex mutex_;
    std::unordered_map<std::uint16_t, std::weak_ptr<const eld::render::Texture>> textures_;
};

}
