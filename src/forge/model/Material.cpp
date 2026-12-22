#include "model/ModelOperations.h"

#include <algorithm>
#include <map>
#include <array>
#include <cmath>
#include <limits>
#include <unordered_map>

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
    const auto& material = materialFor(draft, command.material);
    for (auto* face : selectedFaces(meshFor(draft, selection.mesh), selection)) {
        face->material = material.id;
        // An untextured material cannot reference a native texture basis.
        // Keep editable UVs until the author opts to drop unused attributes.
        if (!material.baseColorTexture) face->textureProjection.reset();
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
    // Fit a common box projection to the mesh, using the dominant axis of
    // each unmapped face. Coplanar faces share UVs at their common vertices.
    // Existing UVs and explicit native projections are kept.
    std::unordered_map<Id, math::Vec3> positions;
    std::array<float,3> minimum{}, maximum{};
    if (command.fitMissingUvs) {
        if (!command.prepareNative)
            throw ForgeError(ErrorKind::Operation, "Fitting missing UVs requires native texture preparation");
        minimum.fill(std::numeric_limits<float>::infinity());
        maximum.fill(-std::numeric_limits<float>::infinity());
        for (const auto& vertex : mesh.vertices) {
            positions.emplace(vertex.id, vertex.position);
            const std::array axes{vertex.position.x, vertex.position.y, vertex.position.z};
            for (std::size_t axis=0; axis<3; ++axis) {
                minimum[axis]=std::min(minimum[axis],axes[axis]);
                maximum[axis]=std::max(maximum[axis],axes[axis]);
            }
        }
    }
    if (command.prepareNative) for (auto* face:selectedFaces(mesh,selection)) {
        for (auto& corner:face->corners) if (corner.color) {
            corner.color->x=corner.color->y=corner.color->z=1;
        }
        // Preserve authored UVs/projections when swapping a texture. For
        // a bare native triangle, its own corners are an exact UV basis.
        if (face->textureProjection ||
            std::any_of(face->corners.begin(),face->corners.end(),[](const auto& c){return c.uv.has_value();}))
            continue;
        if (command.fitMissingUvs) {
            const auto origin=positions.at(face->corners.front().vertex);
            math::Vec3 normal{};
            for (std::size_t i=1; i+1<face->corners.size(); ++i)
                normal=normal+(positions.at(face->corners[i].vertex)-origin)
                    .cross(positions.at(face->corners[i+1].vertex)-origin);
            const std::array magnitudes{std::abs(normal.x),std::abs(normal.y),std::abs(normal.z)};
            const auto axis=static_cast<std::size_t>(std::max_element(magnitudes.begin(),magnitudes.end())-magnitudes.begin());
            const auto u=(axis+1)%3, v=(axis+2)%3;
            const auto width=maximum[u]-minimum[u], height=maximum[v]-minimum[v];
            if (!(magnitudes[axis]>0 && width>0 && height>0) ||
                !std::isfinite(width) || !std::isfinite(height))
                throw ForgeError(ErrorKind::Operation,"Cannot fit UVs to a degenerate face");
            for (auto& corner:face->corners) {
                const auto p=positions.at(corner.vertex);
                const std::array axes{p.x,p.y,p.z};
                corner.uv=math::Vec2{(axes[u]-minimum[u])/width,(axes[v]-minimum[v])/height};
            }
        } else if (face->corners.size()==3) {
            face->corners[0].uv=math::Vec2{0,0};
            face->corners[1].uv=math::Vec2{1,0};
            face->corners[2].uv=math::Vec2{0,1};
        }
    }
}

}
