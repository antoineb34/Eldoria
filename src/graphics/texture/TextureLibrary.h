#pragma once

#include <memory>
#include <mutex>
#include <unordered_map>

#include "image/RgbaImage.h"
#include "image/texture/TextureStore.h"
#include "render/texture/Texture.h"

namespace eld::graphics {

class TextureLibrary {
public:
    explicit TextureLibrary(const eld::assets::image::TextureStore& store);

    std::shared_ptr<const eld::render::Texture> get(assets::image::TextureId id);
    std::shared_ptr<const eld::render::Texture> find(assets::image::TextureId id);
    void invalidate(assets::image::TextureId id);
    std::shared_ptr<const render::Texture> reload(assets::image::TextureId id);
    std::shared_ptr<const eld::render::Texture> create(const RgbaImage& image) const;

private:
    struct Entry {
        std::weak_ptr<const assets::image::IndexedImage> image;
        std::weak_ptr<const render::Texture> texture;
    };

    const assets::image::TextureStore& store_;
    std::mutex mutex_;
    std::unordered_map<assets::image::TextureId, Entry> textures_;
};

}
