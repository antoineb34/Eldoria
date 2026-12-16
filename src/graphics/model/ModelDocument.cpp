#include "ModelDocument.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <utility>

namespace eld::graphics {
namespace {
using namespace model_document;
using Endpoints = std::pair<ModelElementId, ModelElementId>;

Endpoints connection(ModelElementId a, ModelElementId b) {
    return {std::min(a, b), std::max(a, b)};
}

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::invalid_argument(message);
    }
}

bool finite(math::Vec2 v) { return std::isfinite(v.x) && std::isfinite(v.y); }
bool finite(math::Vec3 v) { return finite(math::Vec2{v.x, v.y}) && std::isfinite(v.z); }
bool finite(math::Vec4 v) { return finite(math::Vec3{v.x, v.y, v.z}) && std::isfinite(v.w); }

bool affine(const math::Mat4& m) {
    for (const auto& column : m.m) {
        if (!std::ranges::all_of(column, [](float value) { return std::isfinite(value); })) {
            return false;
        }
    }
    return m.m[0][3] == 0 && m.m[1][3] == 0 && m.m[2][3] == 0 && m.m[3][3] == 1;
}

bool unit(float v) { return v >= 0 && v <= 1; }
bool color(math::Vec3 v) { return unit(v.x) && unit(v.y) && unit(v.z); }

template<class Entries, class Transform>
std::map<ModelElementId, math::Mat4> transforms(const Entries& entries, Transform local) {
    std::map<ModelElementId, math::Mat4> result;
    for (const auto& [id, value] : entries) {
        std::vector<ModelElementId> path;
        std::set<ModelElementId> visiting;
        auto current = std::optional{id};
        while (current && !result.contains(*current)) {
            require(entries.contains(*current), "Hierarchy references a missing parent");
            require(visiting.insert(*current).second, "Model hierarchy contains a cycle");
            path.push_back(*current);
            current = entries.at(*current).parent;
        }
        auto world = current ? result.at(*current) : math::Mat4::identity();
        for (auto it = path.rbegin(); it != path.rend(); ++it) {
            const auto& transform = local(entries.at(*it));
            require(affine(transform), "Model transform must be finite and affine");
            world = transform * world;
            require(affine(world), "Composed model transform must be finite");
            result.emplace(*it, world);
        }
    }
    return result;
}
}

std::vector<ModelElementId> Mesh::edgesAt(ModelElementId vertex) const {
    vertices.at(vertex);
    std::vector<ModelElementId> result;
    for (const auto& [id, edge] : edges) {
        if (edge.a == vertex || edge.b == vertex) {
            result.push_back(id);
        }
    }
    return result;
}

std::vector<ModelElementId> Mesh::facesAt(ModelElementId vertex) const {
    vertices.at(vertex);
    std::vector<ModelElementId> result;
    for (const auto& [id, face] : faces) {
        if (std::ranges::find(face.corners, vertex, &Corner::vertex) != face.corners.end()) {
            result.push_back(id);
        }
    }
    return result;
}

std::vector<ModelElementId> Mesh::facesUsing(ModelElementId edge) const {
    edges.at(edge);
    std::vector<ModelElementId> result;
    for (const auto& [id, face] : faces) {
        if (std::ranges::find(face.corners, edge, &Corner::edge) != face.corners.end()) {
            result.push_back(id);
        }
    }
    return result;
}

std::vector<ModelElementId> Mesh::boundaryEdges() const {
    std::map<ModelElementId, unsigned> count;
    for (const auto& [id, face] : faces) {
        std::set<ModelElementId> unique;
        for (const auto& corner : face.corners) {
            if (unique.insert(corner.edge).second) {
                ++count[corner.edge];
            }
        }
    }
    std::vector<ModelElementId> result;
    for (const auto& [id, uses] : count) {
        if (uses == 1) {
            result.push_back(id);
        }
    }
    return result;
}

std::vector<std::vector<ModelElementId>> Mesh::connectedComponents() const {
    std::map<ModelElementId, std::vector<ModelElementId>> adjacency;
    for (const auto& [id, edge] : edges) {
        adjacency[edge.a].push_back(edge.b);
        adjacency[edge.b].push_back(edge.a);
    }
    std::set<ModelElementId> visited;
    std::vector<std::vector<ModelElementId>> result;
    for (const auto& [id, vertex] : vertices) {
        if (!visited.insert(id).second) {
            continue;
        }
        auto& group = result.emplace_back(1, id);
        for (std::size_t i = 0; i < group.size(); ++i) {
            for (const auto other : adjacency[group[i]]) {
                if (visited.insert(other).second) {
                    group.push_back(other);
                }
            }
        }
        std::ranges::sort(group);
    }
    return result;
}

ModelElementId ModelDocument::allocateId() {
    if (nextId_ == std::numeric_limits<ModelElementId>::max()) {
        throw std::length_error("Model document ID space is exhausted");
    }
    return nextId_++;
}

void ModelDocument::preserveAllocatedIds(const ModelDocument& past) {
    nextId_ = std::max(nextId_, past.nextId_);
}

ModelElementId ModelDocument::addFace(Mesh& mesh, std::span<const ModelElementId> vertices) {
    if (vertices.size() < 3 || !std::ranges::all_of(vertices, [&](auto id) { return mesh.vertices.contains(id); })) {
        throw std::invalid_argument("Face requires at least three valid vertex references");
    }
    const auto id = allocateId();
    Face face;
    for (const auto vertex : vertices) {
        face.corners.push_back({allocateId(), vertex, 0, {}, {}, {}});
    }
    mesh.faces.emplace(id, std::move(face));
    return id;
}

void ModelDocument::rebuildEdges(Mesh& mesh) {
    std::map<Endpoints, ModelElementId> lookup;
    for (const auto& [id, edge] : mesh.edges) {
        lookup.emplace(connection(edge.a, edge.b), id);
    }
    std::set<ModelElementId> used;
    for (auto& [id, face] : mesh.faces) {
        for (std::size_t i = 0; i < face.corners.size(); ++i) {
            auto& corner = face.corners[i];
            const auto ends = connection(corner.vertex, face.corners[(i + 1) % face.corners.size()].vertex);
            const auto [entry, inserted] = lookup.try_emplace(ends, 0);
            if (inserted) {
                entry->second = allocateId();
                mesh.edges.emplace(entry->second, Edge{ends.first, ends.second});
            }
            corner.edge = entry->second;
            used.insert(corner.edge);
        }
    }
    std::erase_if(mesh.edges, [&](const auto& entry) { return !used.contains(entry.first); });
}

std::map<ModelElementId, math::Mat4> ModelDocument::worldTransforms() const {
    return transforms(nodes, [](const auto& node) { return node.local; });
}

std::map<ModelElementId, math::Mat4> Skeleton::worldTransforms() const {
    return transforms(joints, [](const auto& joint) { return joint.bindTransform; });
}

void ModelDocument::validate() const {
    std::set<ModelElementId> ids;
    const auto id = [&](ModelElementId value) {
        require(value != 0 && value < nextId_ && ids.insert(value).second, "Invalid or duplicate model document ID");
    };
    worldTransforms();
    for (const auto& [key, node] : nodes) {
        id(key);
        require(!node.mesh || meshes.contains(*node.mesh), "Node references a missing mesh");
    }
    for (const auto& [key, mesh] : meshes) {
        id(key);
        std::set<Endpoints> edges;
        for (const auto& [vertexId, vertex] : mesh.vertices) {
            id(vertexId);
            require(finite(vertex.position), "Model vertex position must be finite");
        }
        for (const auto& [edgeId, edge] : mesh.edges) {
            id(edgeId);
            require(mesh.vertices.contains(edge.a) && mesh.vertices.contains(edge.b), "Edge references a missing vertex");
            require(edges.insert(connection(edge.a, edge.b)).second, "Mesh contains duplicate edges");
        }
        for (const auto& [projectionId, projection] : mesh.projections) {
            id(projectionId);
            require(std::ranges::all_of(projection.basis, [&](auto vertex) { return mesh.vertices.contains(vertex); }),
                    "Texture projection references a missing vertex");
        }
        for (const auto& [faceId, face] : mesh.faces) {
            id(faceId);
            require(face.corners.size() >= 3, "Face has fewer than three corners");
            require(!face.material || materials.contains(*face.material), "Face references a missing material");
            require(!face.projection || mesh.projections.contains(*face.projection), "Face references a missing texture projection");
            std::set<ModelElementId> vertices;
            for (std::size_t i = 0; i < face.corners.size(); ++i) {
                const auto& corner = face.corners[i];
                id(corner.id);
                const auto edge = mesh.edges.find(corner.edge);
                require(mesh.vertices.contains(corner.vertex) && edge != mesh.edges.end(), "Corner references missing geometry");
                // A collapsed source triangle can be preserved at a conversion boundary.
                require(vertices.insert(corner.vertex).second || face.corners.size() == 3, "Polygon repeats a vertex");
                const auto next = face.corners[(i + 1) % face.corners.size()].vertex;
                require(connection(corner.vertex, next) == connection(edge->second.a, edge->second.b),
                        "Corner edge does not connect to the next corner");
                require(!corner.uv || finite(*corner.uv), "Corner UV must be finite");
                require(!corner.normal || (finite(*corner.normal) && corner.normal->length() > 0), "Corner normal must be finite and nonzero");
                require(!corner.color || (color({corner.color->x, corner.color->y, corner.color->z}) && unit(corner.color->w)), "Corner color is outside [0, 1]");
            }
        }
    }
    for (const auto& [key, material] : materials) {
        id(key);
        require(color(material.color) && (!material.hsl || color(*material.hsl)) && color(material.emissive) &&
                unit(material.opacity) && unit(material.metallic) && unit(material.roughness) &&
                unit(material.alphaCutoff), "Invalid material color or scalar");
        require((!material.baseColorTexture || textures.contains(*material.baseColorTexture)) &&
                (!material.normalTexture || textures.contains(*material.normalTexture)), "Material references a missing texture");
    }
    for (const auto& [key, texture] : textures) {
        id(key);
        if (const auto* image = std::get_if<RgbaImage>(&texture.source)) {
            require(image->width && image->height &&
                    std::uint64_t{image->width} * image->height == image->pixels.size(), "Malformed document image");
        }
    }
    for (const auto& [key, skeleton] : skeletons) {
        id(key);
        skeleton.worldTransforms();
        for (const auto& [jointId, joint] : skeleton.joints) {
            id(jointId);
        }
    }
    for (const auto& [key, skin] : skins) {
        id(key);
        require(meshes.contains(skin.mesh) && skeletons.contains(skin.skeleton), "Skin references a missing mesh or skeleton");
        const auto& joints = skeletons.at(skin.skeleton).joints;
        const auto& vertices = meshes.at(skin.mesh).vertices;
        for (const auto& [joint, inverse] : skin.inverseBind) {
            require(joints.contains(joint) && affine(inverse), "Invalid inverse bind matrix");
        }
        std::map<ModelElementId, double> sums;
        std::set<Endpoints> weights;
        for (const auto& weight : skin.weights) {
            require(vertices.contains(weight.vertex) && joints.contains(weight.joint) &&
                    unit(weight.weight) && weight.weight > 0 &&
                    weights.emplace(weight.vertex, weight.joint).second, "Invalid or duplicate skin influence");
            sums[weight.vertex] += weight.weight;
        }
        for (const auto& [vertex, sum] : sums) {
            require(std::abs(sum - 1.0) <= 0.0001, "Skin weights must sum to one");
        }
    }
    for (const auto& [key, clip] : animations) {
        id(key);
        require(std::isfinite(clip.duration) && clip.duration >= 0, "Invalid animation duration");
        std::set<std::pair<ModelElementId, Channel>> channels;
        for (const auto& track : clip.tracks) {
            const bool target = nodes.contains(track.target) || std::ranges::any_of(skeletons, [&](const auto& entry) {
                return entry.second.joints.contains(track.target);
            });
            require(target && !track.keyframes.empty() && channels.emplace(track.target, track.channel).second,
                    "Invalid or duplicate animation track target");
            float previous = -1;
            for (const auto& frame : track.keyframes) {
                require(frame.time >= 0 && frame.time > previous && frame.time <= clip.duration && finite(frame.value),
                        "Invalid animation keyframe");
                previous = frame.time;
            }
        }
    }
}

}
