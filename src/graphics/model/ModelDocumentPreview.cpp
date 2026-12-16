#include "ModelBuilder.h"

#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>

#include "ModelTransforms.h"
#include "TriangulateFace.h"

namespace eld::graphics {
namespace {

using namespace model_document;

render::RenderMaterial buildMaterial(const ModelDocument& doc, const Material& source,
                                     TextureLibrary& textures,
                                     std::map<ModelElementId, std::shared_ptr<const render::Texture>>& cache) {
    render::RenderMaterial result;
    result.baseColor = {source.color.x, source.color.y, source.color.z, source.opacity};
    result.doubleSided = source.doubleSided;
    result.unlit = source.unlit;
    result.alphaMode = source.alphaMode == AlphaMode::Blend ? render::AlphaMode::Blended :
        source.alphaMode == AlphaMode::Mask ? render::AlphaMode::Masked : render::AlphaMode::Opaque;
    if (source.baseColorTexture) {
        const auto [entry, inserted] = cache.try_emplace(*source.baseColorTexture);
        if (inserted) {
            const auto& input = doc.textures.at(*source.baseColorTexture).source;
            entry->second = std::visit([&](const auto& value) {
                if constexpr (std::is_same_v<std::decay_t<decltype(value)>, RgbaImage>) {
                    return textures.create(value);
                } else {
                    return textures.get(value);
                }
            }, input);
        }
        result.texture = entry->second;
    }
    return result;
}

math::Vec3 position(const math::Mat4& transform, math::Vec3 p) {
    const auto xyzw = transform.transform({p.x, p.y, p.z, 1});
    return {xyzw.x, xyzw.y, xyzw.z};
}

math::Vec3 normal(const math::Mat4& transform, math::Vec3 value, bool reflected) {
    const auto& m = transform.m;
    const math::Vec3 x{m[0][0], m[0][1], m[0][2]}, y{m[1][0], m[1][1], m[1][2]}, z{m[2][0], m[2][1], m[2][2]};
    const auto transformed = y.cross(z) * value.x + z.cross(x) * value.y + x.cross(y) * value.z;
    return (transformed * (reflected ? -1.0f : 1.0f)).normalized();
}

void appendMesh(render::Model& model, const Mesh& source, const math::Mat4& transform,
                const std::map<ModelElementId, std::uint32_t>& materials) {
    const auto orientation = determinant(transform);
    if (orientation == 0) {
        throw std::invalid_argument("Editable model preview requires a nonsingular transform");
    }
    const bool reflected = orientation < 0;
    render::RenderMesh mesh;
    std::map<ModelElementId, math::Vec3> positions;
    for (const auto& [id, vertex] : source.vertices) {
        positions.emplace(id, position(transform, vertex.position));
    }

    std::map<ModelElementId, math::Vec3> smooth;
    std::map<ModelElementId, math::Vec3> normals;
    std::map<ModelElementId, std::vector<std::array<std::size_t, 3>>> faces;
    const auto isSharp = [&](const auto& face, std::size_t i) {
        const auto before = (i + face.corners.size() - 1) % face.corners.size();
        return source.edges.at(face.corners[before].edge).sharp || source.edges.at(face.corners[i].edge).sharp;
    };
    for (const auto& [id, face] : source.faces) {
        if (face.preserveCollapsedTriangle) {
            continue;
        }
        const auto& triangles = faces.emplace(id, triangulateFace(source, face)).first->second;
        math::Vec3 sum;
        for (const auto& t : triangles) {
            const auto a = positions.at(face.corners[t[0]].vertex);
            const auto b = positions.at(face.corners[t[1]].vertex);
            const auto c = positions.at(face.corners[t[2]].vertex);
            sum = sum + (b - a).cross(c - a);
        }
        sum = sum * (reflected ? -1.0f : 1.0f);
        normals[id] = sum.normalized();
        if (face.shading == Shading::Smooth) {
            for (std::size_t i = 0; i < face.corners.size(); ++i) {
                if (!isSharp(face, i)) {
                    auto& accumulated = smooth[face.corners[i].vertex];
                    accumulated = accumulated + sum;
                }
            }
        }
    }

    for (const auto& [id, triangles] : faces) {
        const auto& face = source.faces.at(id);
        const auto material = face.material ? materials.at(*face.material) : 0;
        const auto first = static_cast<std::uint32_t>(mesh.indices.size());
        for (auto triangle : triangles) {
            if (reflected) {
                std::swap(triangle[1], triangle[2]);
            }
            for (const auto index : triangle) {
                const auto& corner = face.corners[index];
                if (model.materials[material].texture && !corner.uv) {
                    throw std::invalid_argument("Textured preview face requires corner UVs");
                }
                math::Vec3 n = normals.at(id);
                if (corner.normal) {
                    n = normal(transform, *corner.normal, reflected);
                } else if (face.shading == Shading::Smooth && !isSharp(face, index)) {
                    const auto average = smooth.at(corner.vertex).normalized();
                    n = average.length() > 0 ? average : n;
                }
                mesh.indices.push_back(static_cast<std::uint32_t>(mesh.vertices.size()));
                mesh.vertices.push_back({positions.at(corner.vertex), n, corner.uv.value_or(math::Vec2{}),
                                         corner.color.value_or(math::Vec4{1, 1, 1, 1})});
            }
        }
        mesh.sections.push_back({first, static_cast<std::uint32_t>(mesh.indices.size()) - first, material,
                                 -static_cast<float>(face.sortPriority) * 0.0001f});
    }
    if (!mesh.indices.empty()) {
        model.meshes.push_back(std::move(mesh));
    }
}

}

std::shared_ptr<const render::Model> ModelBuilder::build(const ModelDocument& document) const {
    document.validate();
    render::Model model;
    model.materials.emplace_back();
    std::map<ModelElementId, std::uint32_t> materials;
    std::map<ModelElementId, std::shared_ptr<const render::Texture>> textures;
    for (const auto& [id, material] : document.materials) {
        materials.emplace(id, static_cast<std::uint32_t>(model.materials.size()));
        model.materials.push_back(buildMaterial(document, material, textures_, textures));
    }
    const auto transforms = document.worldTransforms();
    std::set<ModelElementId> referenced;
    for (const auto& [id, node] : document.nodes) {
        if (node.mesh) {
            referenced.insert(*node.mesh);
            appendMesh(model, document.meshes.at(*node.mesh), transforms.at(id), materials);
        }
    }
    for (const auto& [id, mesh] : document.meshes) {
        if (!referenced.contains(id)) {
            appendMesh(model, mesh, math::Mat4::identity(), materials);
        }
    }
    return render::Model::create(std::move(model));
}

}
