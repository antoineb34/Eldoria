#include "InventoryModel.h"

namespace eld::graphics {

void applyItemRecolors(eld::model::ModelData& model, const eld::item::ItemData& item) {
    for (auto& face : model.faces) {
        for (const auto& recolor : item.recolors) {
            if (face.color == recolor.source) {
                face.color = recolor.destination;
                break;
            }
        }
    }
}

std::optional<eld::model::ModelData> prepareInventoryModel(
    const eld::item::ItemData& item, const eld::model::ModelLoader& models) {
    const auto* source = item.inventoryModelId ? models.find(*item.inventoryModelId) : nullptr;
    if (!source) {
        return std::nullopt;
    }

    auto model = *source;
    model.id = item.id;
    for (auto& vertex : model.vertices) {
        vertex.x *= static_cast<float>(item.scaleX) / 128.0f;
        vertex.y *= static_cast<float>(item.scaleY) / 128.0f;
        vertex.z *= static_cast<float>(item.scaleZ) / 128.0f;
    }
    applyItemRecolors(model, item);
    return model;
}

} // namespace eld::graphics
