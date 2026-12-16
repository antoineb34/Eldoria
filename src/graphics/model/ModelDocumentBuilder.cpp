#include "model/ModelDocumentBuilder.h"

#include <map>
#include <tuple>

#include "model/ModelCoordinates.h"

namespace eld::graphics {

ModelDocument ModelDocumentBuilder::build(const assets::model::Model& source) const {
    using namespace model;
    ModelDocument document;
    Mesh mesh{.id = document.allocateId(), .name = "Cache mesh"};

    for (const auto& vertex : source.vertices) {
        mesh.vertices.push_back({document.allocateId(), toGraphicsPosition(vertex), vertex.skin});
    }
    for (const auto& mapping : source.textureMappings) {
        mesh.projections.push_back({document.allocateId(),
            {mesh.vertices.at(mapping.originVertex).id, mesh.vertices.at(mapping.uVertex).id,
             mesh.vertices.at(mapping.vVertex).id}});
    }

    using Key = std::tuple<std::uint16_t, std::uint8_t, std::optional<assets::image::TextureId>>;
    std::map<Key, Id> materials;
    std::map<assets::image::TextureId, Id> textures;
    for (const auto& native : source.faces) {
        auto [material, newMaterial] = materials.try_emplace({native.color, native.alpha, native.textureId}, 0);
        if (newMaterial) {
            material->second = document.allocateId();
            const auto rgba = expandNativeColor(native.color, native.alpha);
            Material result{.id = material->second, .color = {rgba.x, rgba.y, rgba.z},
                .opacity = 1.0 - double(native.alpha) / 255.0,
                .opacityMode = native.alpha ? OpacityMode::Blend : OpacityMode::Opaque};
            if (native.textureId) {
                auto [texture, newTexture] = textures.try_emplace(*native.textureId, 0);
                if (newTexture) {
                    texture->second = document.allocateId();
                    document.textures.push_back({texture->second, {}, *native.textureId});
                }
                result.baseColorTexture = texture->second;
                result.color = {1, 1, 1};
                if (!native.alpha) {
                    result.opacityMode = OpacityMode::Mask;
                }
            } else {
                result.nativeColor = native.color;
            }
            document.materials.push_back(std::move(result));
        }

        Face face{.id = document.allocateId(), .material = material->second,
            .shading = (native.renderType & 1) ? Shading::Flat : Shading::Smooth,
            .nativePriority = native.priority, .nativeGroup = native.skin};
        if (native.textureMappingIndex) {
            face.textureProjection = mesh.projections.at(*native.textureMappingIndex).id;
        }
        for (const auto index : {native.a, native.b, native.c}) {
            const auto& vertex = mesh.vertices.at(index);
            Corner corner{.id = document.allocateId(), .vertex = vertex.id, .edge = 0};
            if (native.textureMappingIndex) {
                const auto& basis = source.textureMappings.at(*native.textureMappingIndex);
                corner.uv = projectUv(vertex.position, mesh.vertices.at(basis.originVertex).position,
                    mesh.vertices.at(basis.uVertex).position, mesh.vertices.at(basis.vVertex).position);
            }
            face.corners.push_back(corner);
        }
        mesh.faces.push_back(std::move(face));
    }

    connectFaces(document, mesh);
    document.nodes.push_back({.id = document.allocateId(), .name = "Cache model", .mesh = mesh.id});
    document.meshes.push_back(std::move(mesh));
    return document;
}

}
