#include "model/ModelBuilder.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <unordered_map>

#include "model/document/ModelDocument.h"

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

std::unordered_map<Id, render::SkinInfluences> vertexInfluences(const Skin& skin, const Skeleton& skeleton) {
    if (skeleton.joints.empty() || skeleton.joints.size() > 65536) {
        throw std::invalid_argument("Render skin requires between one and 65536 joints");
    }
    std::unordered_map<Id, std::uint16_t> joints;
    for (std::size_t index = 0; index < skeleton.joints.size(); ++index) {
        joints.emplace(skeleton.joints[index].id, static_cast<std::uint16_t>(index));
    }
    std::unordered_map<Id, render::SkinInfluences> vertices;
    for (const auto& source : skin.weights) {
        if (source.weight == 0) {
            continue;
        }
        auto& vertex = vertices[source.vertex];
        const auto joint = joints.at(source.joint);
        const auto weight = static_cast<float>(source.weight);
        if (weight == 0) {
            throw std::invalid_argument("Render skin weight is below the storage range");
        }
        for (std::size_t index = 0; index < vertex.weights.size(); ++index) {
            if (vertex.weights[index] == 0 || vertex.joints[index] == joint) {
                vertex.joints[index] = joint;
                vertex.weights[index] += weight;
                break;
            }
            if (index + 1 == vertex.weights.size()) {
                throw std::invalid_argument("Render skin supports up to four influences per vertex");
            }
        }
    }
    return vertices;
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
                address(texture.sampling.u), address(texture.sampling.v),
                texture.sampling.minification,
                texture.sampling.mipmap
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
    std::unordered_map<Id, const Skin*> skins;
    for (const auto& skin : document.skins) {
        skins.emplace(skin.id, &skin);
    }
    std::unordered_map<Id, const Skeleton*> skeletons;
    for (const auto& skeleton : document.skeletons) {
        skeletons.emplace(skeleton.id, &skeleton);
    }
    for (const auto& node : document.nodes) {
        if (!node.mesh) {
            continue;
        }
        render::RenderMesh mesh;
        const auto& source = *sources.at(*node.mesh);
        mesh.sourceMeshId = source.id;
        for (const auto& edge : source.edges)
            mesh.sourceEdges.push_back({edge.id,edge.a,edge.b});
        std::unordered_map<Id, render::SkinInfluences> influences;
        if (node.skin) {
            const auto& skin = *skins.at(*node.skin);
            const auto& skeleton = *skeletons.at(skin.skeleton);
            influences = vertexInfluences(skin, skeleton);
            mesh.jointCount = static_cast<std::uint32_t>(skeleton.joints.size());
        }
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
        if (mesh.jointCount) {
            mesh.influences.reserve(triangles.size() * 3);
        }
        for (const auto& triangle : triangles) {
            const auto& face = *triangle.face;
            mesh.sourceFaceIds.push_back(face.id);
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
                mesh.sourceVertexIds.push_back(corner.vertex);
                mesh.indices.push_back(static_cast<std::uint32_t>(mesh.vertices.size()));
                mesh.vertices.push_back({positions.at(corner.vertex), normal,
                    corner.uv.value_or(math::Vec2{}), corner.color.value_or(math::Vec4{1, 1, 1, 1})});
                if (mesh.jointCount) {
                    const auto weight = influences.find(corner.vertex);
                    mesh.influences.push_back(weight == influences.end() ? render::SkinInfluences{} : weight->second);
                }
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
