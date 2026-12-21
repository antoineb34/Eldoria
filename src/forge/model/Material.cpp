#include "model/ModelOperations.h"

#include <algorithm>
#include <map>

#include "session/Validation.h"
#include "graphics/model/ModelAttributes.h"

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
    auto& mesh = meshFor(draft, selection.mesh);
    if (!command.texture) {
        // Removing the image must remove the dependent native projection
        // and UV attributes, not leave an invalid untextured native face.
        for (auto* face:selectedFaces(mesh,selection)) {
            if (!face->material || !materialFor(draft,*face->material).baseColorTexture) continue;
            face->textureProjection.reset();
            for (auto& corner:face->corners) corner.uv.reset();
        }
        editFaceMaterials(draft, selection, [](auto& material) {
            if (!material.baseColorTexture) return;
            material.baseColorTexture.reset();
            if (material.opacityMode == OpacityMode::Mask)
                material.opacityMode = material.opacity == 1 ? OpacityMode::Opaque : OpacityMode::Blend;
            // Textured native surfaces have white modulation, not a packed
            // face color. Supply an exactly representable neutral gray.
            if (!material.nativeColor) {
                constexpr std::uint16_t gray=64;
                const auto c=graphics::expandNativeColor(gray,0);
                material.color={c.x,c.y,c.z};
                material.nativeColor=gray;
            }
        });
        return;
    }
    auto& textures = draft.document.textures;
    const auto old = std::ranges::find_if(textures, [&](const auto& texture) {
        const auto* id = std::get_if<assets::image::TextureId>(&texture.source);
        return id && *id == *command.texture;
    });
    const auto id = old == textures.end() ? draft.document.allocateId() : old->id;
    if (old == textures.end()) {
        textures.push_back({.id = id, .name = "Cache texture " + std::to_string(*command.texture),
            .source = *command.texture});
    }
    editFaceMaterials(draft, selection, [&](auto& material) {
        material.baseColorTexture = id;
        if (command.prepareNative) {
            material.color={1,1,1};
            material.nativeColor.reset();
        }
        if (material.opacityMode == OpacityMode::Opaque) {
            material.opacityMode = OpacityMode::Mask;
        }
    });
    if (command.prepareNative) for (auto* face:selectedFaces(mesh,selection)) {
        for (auto& corner:face->corners) if (corner.color) {
            corner.color->x=corner.color->y=corner.color->z=1;
        }
        // Preserve authored UVs/projections when swapping a texture. For
        // a bare native triangle, its own corners are an exact UV basis.
        if (!face->textureProjection && face->corners.size()==3 &&
            std::none_of(face->corners.begin(),face->corners.end(),[](const auto& c){return c.uv.has_value();})) {
            face->corners[0].uv=math::Vec2{0,0};
            face->corners[1].uv=math::Vec2{1,0};
            face->corners[2].uv=math::Vec2{0,1};
        }
    }
}

}
