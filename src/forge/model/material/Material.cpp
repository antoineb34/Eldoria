#include "model/ModelOperations.h"

#include <algorithm>
#include <map>

#include "session/Validation.h"

namespace eld::forge {
namespace {
using namespace graphics::model;

template<class Edit>
void editFaceMaterials(ModelDraft& draft, const ModelSelection& selection, Edit edit) {
    std::map<std::optional<Id>, Id> variants;
    auto& mesh = meshFor(draft, selection.mesh);
    for (auto* face : selectedFaces(mesh, selection)) {
        auto [entry, inserted] = variants.try_emplace(face->material, 0);
        if (inserted) {
            auto material = face->material ? materialFor(draft, *face->material) : Material{.id = 0};
            material.id = draft.document.allocateId();
            material.name = "Material " + std::to_string(material.id);
            edit(material);
            entry->second = material.id;
            draft.document.materials.push_back(std::move(material));
        }
        face->material = entry->second;
    }
}
}

void apply(ModelDraft& draft, const CreateModelMaterial& command) {
    if (command.name.empty() || std::ranges::any_of(draft.document.materials, [&](const auto& material) {
        return material.name == command.name;
    })) {
        throw ForgeError(ErrorKind::Operation, "Material requires a unique name");
    }
    draft.document.materials.push_back({.id = draft.document.allocateId(), .name = command.name,
        .color = command.color, .opacity = command.opacity,
        .opacityMode = command.opacity == 1 ? OpacityMode::Opaque : OpacityMode::Blend});
}

void apply(ModelDraft& draft, const AssignModelMaterial& command) {
    const auto& selection = selectionFor(draft, command.selection, true);
    const auto id = materialFor(draft, command.material).id;
    for (auto* face : selectedFaces(meshFor(draft, selection.mesh), selection)) {
        face->material = id;
    }
}

void apply(ModelDraft& draft, const RecolorFaces& command) {
    const auto& selection = selectionFor(draft, command.selection, true);
    editFaceMaterials(draft, selection, [&](auto& material) {
        material.color = command.color;
        material.nativeColor.reset();
    });
}

void apply(ModelDraft& draft, const RetextureFaces& command) {
    const auto& selection = selectionFor(draft, command.selection, true);
    auto& textures = draft.document.textures;
    const auto old = std::ranges::find_if(textures, [&](const auto& texture) {
        const auto* id = std::get_if<assets::image::TextureId>(&texture.source);
        return id && *id == command.texture;
    });
    const auto id = old == textures.end() ? draft.document.allocateId() : old->id;
    if (old == textures.end()) {
        textures.push_back({.id = id, .name = "Cache texture " + std::to_string(command.texture),
            .source = command.texture});
    }
    editFaceMaterials(draft, selection, [&](auto& material) {
        material.baseColorTexture = id;
        if (material.opacityMode == OpacityMode::Opaque) {
            material.opacityMode = OpacityMode::Mask;
        }
    });
}

}
