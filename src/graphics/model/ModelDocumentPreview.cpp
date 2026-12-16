#include "model/ModelBuilder.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <unordered_map>

#include "model/ModelDocument.h"

namespace eld::graphics {
namespace {

using namespace model;

math::Vec3 normalized(math::Vec3 value) {
    const auto length = value.length();
    return length > 0 && std::isfinite(length) ? value * (1.0f / length) : math::Vec3{0, 0, 1};
}

render::TextureAddressMode address(AddressMode mode) {
    return mode == AddressMode::Clamp ? render::TextureAddressMode::Clamp : render::TextureAddressMode::Repeat;
}

}

std::shared_ptr<const render::RenderModel> ModelBuilder::build(const ModelDocument& document) const {
    document.validate();
    const auto world = worldTransforms(document);
    render::RenderModel result;
    result.materials.emplace_back();
    std::unordered_map<Id, const model::Texture*> textureSources;
    for (const auto& texture : document.textures) {
        textureSources.emplace(texture.id, &texture);
    }
    std::unordered_map<Id, std::shared_ptr<const render::Texture>> builtTextures;
    std::unordered_map<Id, std::uint32_t> materials;
    for (const auto& source : document.materials) {
        render::RenderMaterial material{
            .baseColor = {source.color.x, source.color.y, source.color.z,
                          source.opacityMode == OpacityMode::Opaque ? 1.0f : static_cast<float>(source.opacity)},
            .doubleSided = source.doubleSided, .unlit = source.shading == Shading::Unlit
        };
        if (source.baseColorTexture) {
            const auto& texture = *textureSources.at(*source.baseColorTexture);
            auto [entry, inserted] = builtTextures.try_emplace(texture.id);
            if (inserted) {
                if (const auto* id = std::get_if<assets::image::TextureId>(&texture.source)) {
                    entry->second = textures_.find(*id);
                } else {
                    entry->second = textures_.create(std::get<RgbaImage>(texture.source));
                }
            }
            material.texture = entry->second;
            material.sampler = {
                texture.sampling.linear ? render::TextureFilter::Linear : render::TextureFilter::Nearest,
                address(texture.sampling.u), address(texture.sampling.v)
            };
        }
        switch (source.opacityMode) {
        case OpacityMode::Opaque: break;
        case OpacityMode::Mask: material.alphaMode = render::AlphaMode::Masked; break;
        case OpacityMode::Blend: material.alphaMode = render::AlphaMode::Blended; break;
        }
        materials.emplace(source.id, result.materials.size());
        result.materials.push_back(std::move(material));
    }

    std::unordered_map<Id, const Mesh*> sources;
    for (const auto& mesh : document.meshes) {
        sources.emplace(mesh.id, &mesh);
    }
    for (const auto& node : document.nodes) {
        if (!node.mesh) {
            continue;
        }
        render::RenderMesh mesh;
        const auto& source = *sources.at(*node.mesh);
        const auto& transform = world.at(node.id);
        const math::Vec3 vx{transform.m[0][0], transform.m[0][1], transform.m[0][2]};
        const math::Vec3 vy{transform.m[1][0], transform.m[1][1], transform.m[1][2]};
        const math::Vec3 vz{transform.m[2][0], transform.m[2][1], transform.m[2][2]};
        const auto nx = vy.cross(vz), ny = vz.cross(vx), nz = vx.cross(vy);
        const auto reflected = vx.dot(nx) < 0;
        std::unordered_map<Id, math::Vec3> positions;
        std::unordered_map<Id, math::Vec3> smooth;
        for (const auto& vertex : source.vertices) {
            const auto p = transform.transformPoint(vertex.position);
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                throw std::invalid_argument("Preview position is outside the finite render coordinate range");
            }
            positions.emplace(vertex.id, p);
            smooth.emplace(vertex.id, math::Vec3{});
        }

        struct PreviewTriangle {
            const Face* face;
            std::array<std::size_t, 3> corners;
            math::Vec3 normal;
        };
        std::vector<PreviewTriangle> triangles;
        for (const auto& face : source.faces) {
            for (auto corners : triangulate(source, face)) {
                if (reflected) {
                    std::swap(corners[1], corners[2]);
                }
                const auto a = positions.at(face.corners[corners[0]].vertex);
                const auto b = positions.at(face.corners[corners[1]].vertex);
                const auto c = positions.at(face.corners[corners[2]].vertex);
                const auto normal = normalized((b - a).cross(c - a));
                if (face.shading == Shading::Smooth) {
                    for (const auto corner : corners) {
                        auto& shared = smooth.at(face.corners[corner].vertex);
                        shared = shared + normal;
                    }
                }
                triangles.push_back({&face, corners, normal});
            }
        }
        if (triangles.size() > std::numeric_limits<std::uint32_t>::max() / 3) {
            throw std::length_error("Model preview exceeds the render index width");
        }
        for (const auto& triangle : triangles) {
            const auto& face = *triangle.face;
            const auto first = static_cast<std::uint32_t>(mesh.indices.size());
            const auto material = face.material ? materials.at(*face.material) : 0;
            for (const auto index : triangle.corners) {
                const auto& corner = face.corners[index];
                auto normal = triangle.normal;
                if (corner.normal) {
                    const auto authored = *corner.normal;
                    const auto transformed = nx * authored.x + ny * authored.y + nz * authored.z;
                    normal = normalized(transformed * (reflected ? -1.0f : 1.0f));
                } else if (face.shading == Shading::Smooth) {
                    normal = normalized(smooth.at(corner.vertex));
                }
                mesh.indices.push_back(static_cast<std::uint32_t>(mesh.vertices.size()));
                mesh.vertices.push_back({positions.at(corner.vertex), normal,
                    corner.uv.value_or(math::Vec2{}), corner.color.value_or(math::Vec4{1, 1, 1, 1})});
            }
            mesh.sections.push_back({first, 3, material});
        }
        if (!mesh.indices.empty()) {
            result.meshes.push_back(std::move(mesh));
        }
    }
    return render::RenderModel::create(std::move(result));
}

}
