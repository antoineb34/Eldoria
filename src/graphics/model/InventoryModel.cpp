#include "InventoryModel.h"

namespace eld::graphics {
namespace {

void appendWornModel(
    eld::assets::model::Model& player, const eld::assets::model::Model& worn, std::int8_t maleYOffset
) {
    const auto vertexStart = static_cast<std::uint32_t>(player.vertices.size());
    const auto mappingStart = static_cast<std::uint32_t>(player.textureMappings.size());

    // Worn items are authored in player-model space. Preserve their native skin
    // labels so the tool and hands are transformed in the same skeleton.
    for (auto vertex : worn.vertices) {
        vertex.y += maleYOffset;
        player.vertices.push_back(vertex);
    }
    for (auto mapping : worn.textureMappings) {
        mapping.originVertex += vertexStart;
        mapping.uVertex += vertexStart;
        mapping.vVertex += vertexStart;
        player.textureMappings.push_back(mapping);
    }
    for (auto face : worn.faces) {
        face.a += vertexStart;
        face.b += vertexStart;
        face.c += vertexStart;
        if (face.textureMappingIndex) {
            *face.textureMappingIndex += mappingStart;
        }
        player.faces.push_back(face);
    }
}

} // namespace

void applyItemRecolors(eld::assets::model::Model& model, const eld::item::ItemDefinition& item) {
    for (auto& face : model.faces) {
        for (const auto& recolor : item.recolors) {
            if (face.color == recolor.source) {
                face.color = recolor.destination;
                break;
            }
        }
    }
}

std::optional<eld::assets::model::Model> prepareInventoryModel(
    const eld::item::ItemDefinition& item, const eld::assets::model::ModelStore& models) {
    const auto source = item.inventoryModelId ? models.find(*item.inventoryModelId) : nullptr;
    if (!source) {
        return std::nullopt;
    }

    auto model = *source;
    for (auto& vertex : model.vertices) {
        vertex.x *= static_cast<float>(item.scaleX) / 128.0f;
        vertex.y *= static_cast<float>(item.scaleY) / 128.0f;
        vertex.z *= static_cast<float>(item.scaleZ) / 128.0f;
    }
    applyItemRecolors(model, item);
    return model;
}

std::optional<eld::assets::model::Model> prepareWornMaleModel(
    const eld::assets::model::Model& body, const eld::item::ItemDefinition& item,
    const eld::assets::model::ModelStore& models) {
    auto appearance = body;
    bool attached = false;
    for (const auto id : item.maleModelIds) {
        if (!id) {
            continue;
        }
        const auto worn = models.find(*id);
        if (!worn) {
            return std::nullopt;
        }
        auto wornAppearance = *worn;
        applyItemRecolors(wornAppearance, item);
        appendWornModel(appearance, wornAppearance, item.maleModelOffset);
        attached = true;
    }
    if (!attached) {
        return std::nullopt;
    }
    return appearance;
}

} // namespace eld::graphics
