#include "TextureLibrary.h"

#include <stdexcept>

#include "image/ImageBuilder.h"
#include "texture/TextureBuilder.h"

namespace eld::graphics {

TextureLibrary::TextureLibrary(const assets::image::TextureStore& store) : store_(store) {}

std::shared_ptr<const render::Texture> TextureLibrary::get(assets::image::TextureId id) {
    if (auto texture = find(id)) {
        return texture;
    }
    throw std::out_of_range("Texture ID does not exist: " + std::to_string(id));
}

std::shared_ptr<const render::Texture> TextureLibrary::find(assets::image::TextureId id) {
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

    auto texture = create(ImageBuilder{}.build(*image, ImageBounds::Canvas));
    textures_.insert_or_assign(id, Entry{image, texture});
    return texture;
}

void TextureLibrary::invalidate(assets::image::TextureId id) {
    std::lock_guard lock(mutex_);
    textures_.erase(id);
}

std::shared_ptr<const render::Texture> TextureLibrary::reload(assets::image::TextureId id) {
    store_.refresh();
    invalidate(id);
    return get(id);
}

std::shared_ptr<const render::Texture> TextureLibrary::create(const RgbaImage& image) const {
    return TextureBuilder{}.build(image);
}

}
