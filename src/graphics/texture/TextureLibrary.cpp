#include "TextureLibrary.h"

#include <stdexcept>

#include "texture/TextureStore.h"

namespace eld::graphics {

TextureLibrary::TextureLibrary(const texture::TextureStore& store) : store_(store) {}

std::shared_ptr<const render::Texture> TextureLibrary::get(texture::TextureId id) {
    if (auto texture = find(id)) {
        return texture;
    }
    throw std::out_of_range("Texture ID does not exist: " + std::to_string(id));
}

std::shared_ptr<const render::Texture> TextureLibrary::find(texture::TextureId id) {
    std::lock_guard lock(mutex_);
    const auto image = store_.find(id);
    if (!image) {
        return {};
    }
    if (const auto cached = textures_.find(id); cached != textures_.end() && cached->second.image.lock() == image) {
        if (auto texture = cached->second.texture.lock()) {
            return texture;
        }
    }

    auto texture = create(*image);
    textures_.insert_or_assign(id, Entry{image, texture});
    return texture;
}

std::shared_ptr<const render::Texture> TextureLibrary::create(const texture::NativeImage& image) const {
    return builder_.build(image);
}

}
