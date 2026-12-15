#include "TextureLibrary.h"

#include "texture/TextureStore.h"

namespace eld::graphics {

TextureLibrary::TextureLibrary(const eld::texture::TextureStore& store) : store_(store) {}

std::shared_ptr<const eld::render::Texture> TextureLibrary::get(std::uint16_t id) {
    std::lock_guard lock(mutex_);
    if (const auto cached = textures_.find(id); cached != textures_.end()) {
        if (auto texture = cached->second.lock()) {
            return texture;
        }
    }

    auto texture = create(store_.get(id));
    textures_.insert_or_assign(id, texture);
    return texture;
}

std::shared_ptr<const eld::render::Texture> TextureLibrary::find(std::uint16_t id) {
    return store_.contains(id) ? get(id) : nullptr;
}

std::shared_ptr<const eld::render::Texture> TextureLibrary::create(const eld::texture::NativeImage& data) const {
    return builder_.build(data);
}

}
