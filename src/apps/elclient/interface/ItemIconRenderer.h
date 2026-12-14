#pragma once

#include <cstdint>

#include "image/ImageData.h"
#include "item/ItemLoader.h"
#include "model/ModelLoader.h"
#include "render/texture/TextureManager.h"
#include "texture/TextureSystem.h"

namespace eld::client {

class ItemIconRenderer {
public:
    ItemIconRenderer(const eld::item::ItemLoader& items, const eld::model::ModelLoader& models,
                     eld::graphics::TextureSystem& textureSystem,
                     const eld::render::TextureManager& textures);

    std::uint16_t visualItem(std::uint16_t itemId, std::uint32_t quantity) const;
    eld::image::ImageData render(std::uint16_t visualId) const;

private:
    eld::image::ImageData renderModel(const eld::item::ItemData& item, float zoomScale) const;

    const eld::item::ItemLoader& items_;
    const eld::model::ModelLoader& models_;
    eld::graphics::TextureSystem& textureSystem_;
    const eld::render::TextureManager& textures_;
};

} // namespace eld::client
