#include "ModelDocumentBuilder.h"

#include <tuple>

#include "ModelColor.h"
#include "ModelCoordinates.h"

namespace eld::graphics {

ModelDocument ModelDocumentBuilder::build(const assets::model::Model& model) const {
    using namespace model_document;
    ModelDocument doc;
    const auto meshId = doc.allocateId();
    auto& mesh = doc.meshes[meshId];
    doc.nodes.emplace(doc.allocateId(), Node{.mesh = meshId});
    std::vector<ModelElementId> vertices;
    vertices.reserve(model.vertices.size());
    for (const auto& vertex : model.vertices) {
        const auto id = doc.allocateId();
        vertices.push_back(id);
        mesh.vertices.emplace(id, Vertex{toGraphicsPosition(vertex), vertex.skin});
    }

    std::vector<ModelElementId> projections;
    projections.reserve(model.textureMappings.size());
    for (const auto& basis : model.textureMappings) {
        const auto id = doc.allocateId();
        projections.push_back(id);
        mesh.projections.emplace(id, TextureProjection{{vertices.at(basis.originVertex),
                                                         vertices.at(basis.uVertex), vertices.at(basis.vVertex)}});
    }

    std::map<std::uint16_t, ModelElementId> textures;
    std::map<std::tuple<std::uint16_t, std::uint8_t, bool>, ModelElementId> materials;
    for (const auto& source : model.faces) {
        const std::array corners{vertices.at(source.a), vertices.at(source.b), vertices.at(source.c)};
        auto& face = mesh.faces.at(doc.addFace(mesh, corners));
        face.shading = source.renderType == 1 ? Shading::Flat : Shading::Smooth;
        const auto a = mesh.vertices.at(corners[0]).position;
        const auto b = mesh.vertices.at(corners[1]).position;
        const auto c = mesh.vertices.at(corners[2]).position;
        face.preserveCollapsedTriangle = (b - a).cross(c - a).length() == 0;
        face.sortPriority = source.priority;
        face.deformationGroup = source.skin;

        const auto [material, added] = materials.try_emplace({source.color, source.alpha, source.textureId.has_value()}, 0);
        if (added) {
            material->second = doc.allocateId();
            auto& surface = doc.materials[material->second];
            surface.opacity = 1.0f - static_cast<float>(source.alpha) / 255.0f;
            surface.alphaMode = source.alpha ? AlphaMode::Blend : AlphaMode::Opaque;
            if (source.textureId) {
                const auto [texture, newTexture] = textures.try_emplace(*source.textureId, 0);
                if (newTexture) {
                    texture->second = doc.allocateId();
                    doc.textures.emplace(texture->second, Texture{.source = *source.textureId});
                }
                surface.baseColorTexture = texture->second;
                if (source.alpha == 0) {
                    surface.alphaMode = AlphaMode::Mask;
                }
            } else {
                surface.hsl = unpackHsl(source.color);
                surface.color = hslToRgb(*surface.hsl);
            }
        }
        face.material = material->second;
        if (source.textureMappingIndex) {
            face.projection = projections.at(*source.textureMappingIndex);
            const auto& basis = mesh.projections.at(*face.projection).basis;
            const auto position = [&](auto id) { return mesh.vertices.at(id).position; };
            for (auto& corner : face.corners) {
                corner.uv = projectUv(position(corner.vertex), position(basis[0]), position(basis[1]), position(basis[2]));
            }
        }
    }
    doc.rebuildEdges(mesh);
    doc.validate();
    return doc;
}

}
