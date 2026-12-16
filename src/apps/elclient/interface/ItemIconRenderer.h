#pragma once

#include <cstdint>

#include "image/RgbaImage.h"
#include "definition/item/ItemStore.h"
#include "model/ModelStore.h"
#include "texture/TextureLibrary.h"

namespace eld::client {

class ItemIconRenderer {
public:
    ItemIconRenderer(const eld::item::ItemStore& items, const eld::assets::model::ModelStore& models,
                     eld::graphics::TextureLibrary& textures);

    std::uint16_t visualItem(std::uint16_t itemId, std::uint32_t quantity) const;
    eld::graphics::RgbaImage render(std::uint16_t visualId) const;

private:
    eld::graphics::RgbaImage renderModel(const eld::item::ItemDefinition& item, float zoomScale) const;

    const eld::item::ItemStore& items_;
    const eld::assets::model::ModelStore& models_;
    eld::graphics::TextureLibrary& textures_;
};

} // namespace eld::client
