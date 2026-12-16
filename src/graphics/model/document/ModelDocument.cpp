#include "model/document/ModelDocument.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <ranges>
#include <unordered_set>

#include "model/ModelCompileError.h"

namespace eld::graphics {
namespace {

using namespace model;
using Kind = ModelCompileErrorKind;

[[noreturn]] void reject(Kind kind, const char* message) {
    throw ModelCompileError(kind, message);
}

bool finite(math::Vec2 value) {
    return std::isfinite(value.x) && std::isfinite(value.y);
}

bool finite(math::Vec3 value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

bool finite(math::Vec4 value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) && std::isfinite(value.w);
}

bool finite(const math::Mat4& value) {
    for (const auto& row : value.m) {
        if (!std::ranges::all_of(row, [](float item) { return std::isfinite(item); })) {
            return false;
        }
    }
    return true;
}

bool unit(double value) {
    return std::isfinite(value) && value >= 0 && value <= 1;
}

template<class T>
std::unordered_map<Id, const T*> index(const std::vector<T>& values, std::unordered_set<Id>& ids) {
    std::unordered_map<Id, const T*> result;
    result.reserve(values.size());
    for (const auto& value : values) {
        if (value.id == 0 || !ids.insert(value.id).second) {
            reject(Kind::Index, "Model document contains a zero or duplicate ID");
        }
        result.emplace(value.id, &value);
    }
    return result;
}

struct Point {
    double x;
    double y;
};

double cross(Point a, Point b, Point c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

bool segmentContains(Point a, Point b, Point p) {
    return std::min(a.x, b.x) <= p.x && p.x <= std::max(a.x, b.x) &&
           std::min(a.y, b.y) <= p.y && p.y <= std::max(a.y, b.y);
}

bool intersects(Point a, Point b, Point c, Point d) {
    const auto cSide = cross(a, b, c);
    const auto dSide = cross(a, b, d);
    const auto aSide = cross(c, d, a);
    const auto bSide = cross(c, d, b);
    if (cSide * dSide < 0 && aSide * bSide < 0) {
        return true;
    }
    return (cSide == 0 && segmentContains(a, b, c)) || (dSide == 0 && segmentContains(a, b, d)) ||
           (aSide == 0 && segmentContains(c, d, a)) || (bSide == 0 && segmentContains(c, d, b));
}

}

math::Mat4 model::Transform::matrix() const {
    if (affine) {
        return *affine;
    }
    if (!finite(position) || !finite(rotation) || !finite(scale)) {
        reject(Kind::Coordinate, "Model transform contains a nonfinite component");
    }
    const auto [x, y, z, w] = rotation;
    if (std::abs(x*x + y*y + z*z + w*w - 1) > 0.0001f) {
        reject(Kind::Coordinate, "Model transform requires a unit quaternion");
    }

    auto basis = math::Mat4::identity();
    basis.m[0][0] = 1 - 2 * (y*y + z*z);
    basis.m[0][1] = 2 * (x*y + z*w);
    basis.m[0][2] = 2 * (x*z - y*w);
    basis.m[1][0] = 2 * (x*y - z*w);
    basis.m[1][1] = 1 - 2 * (x*x + z*z);
    basis.m[1][2] = 2 * (y*z + x*w);
    basis.m[2][0] = 2 * (x*z + y*w);
    basis.m[2][1] = 2 * (y*z - x*w);
    basis.m[2][2] = 1 - 2 * (x*x + y*y);
    return math::Mat4::scale(scale) * basis * math::Mat4::translation(position);
}

model::Id ModelDocument::allocateId() {
    if (nextId_ == std::numeric_limits<Id>::max()) {
        throw std::length_error("Model document has no remaining IDs");
    }
    return nextId_++;
}

void connectFaces(ModelDocument& document, model::Mesh& mesh) {
    std::map<std::pair<Id, Id>, Id> byVertices;
    std::unordered_map<Id, std::pair<Id, Id>> byId;
    for (const auto& edge : mesh.edges) {
        const std::pair<Id, Id> key = std::minmax(edge.a, edge.b);
        byVertices.try_emplace(key, edge.id);
        byId.emplace(edge.id, key);
    }
    for (auto& face : mesh.faces) {
        for (std::size_t i = 0; i < face.corners.size(); ++i) {
            auto& corner = face.corners[i];
            const auto next = face.corners[(i + 1) % face.corners.size()].vertex;
            const std::pair<Id, Id> key = std::minmax(corner.vertex, next);
            const auto old = byId.find(corner.edge);
            if (old != byId.end() && old->second == key) {
                continue;
            }
            auto [found, inserted] = byVertices.try_emplace(key, 0);
            if (inserted) {
                found->second = document.allocateId();
                mesh.edges.push_back({found->second, key.first, key.second});
            }
            corner.edge = found->second;
        }
    }
}

std::unordered_map<model::Id, math::Mat4> worldTransforms(const ModelDocument& document) {
    return worldTransforms(document, {});
}

std::unordered_map<model::Id, math::Mat4> worldTransforms(
    const ModelDocument& document, const std::unordered_map<model::Id, model::Transform>& localOverrides) {
    std::unordered_set<Id> ids;
    const auto nodes = index(document.nodes, ids);
    std::unordered_map<Id, math::Mat4> result;
    for (const auto& node : document.nodes) {
        std::vector<const Node*> chain;
        std::unordered_set<Id> seen;
        auto* current = &node;
        auto parentWorld = math::Mat4::identity();
        while (current) {
            if (const auto built = result.find(current->id); built != result.end()) {
                parentWorld = built->second;
                break;
            }
            if (!seen.insert(current->id).second) {
                reject(Kind::Scene, "Model node hierarchy contains a cycle");
            }
            chain.push_back(current);
            if (current->parent && !nodes.contains(*current->parent)) {
                reject(Kind::Scene, "Model node references a missing parent");
            }
            current = current->parent ? nodes.at(*current->parent) : nullptr;
        }
        for (const auto* member : chain | std::views::reverse) {
            const auto override = localOverrides.find(member->id);
            const auto local = (override != localOverrides.end() ? override->second : member->transform).matrix();
            if (!finite(local) || local.m[0][3] != 0 || local.m[1][3] != 0 ||
                local.m[2][3] != 0 || local.m[3][3] != 1) {
                reject(Kind::Coordinate, "Model transform must be finite and affine");
            }
            parentWorld = local * parentWorld;
            if (!finite(parentWorld)) {
                reject(Kind::Coordinate, "Model transform exceeds the world coordinate range");
            }
            result.emplace(member->id, parentWorld);
        }
    }
    return result;
}

void ModelDocument::validate() const {
    std::unordered_set<Id> ids;
    const auto nodeIds = index(nodes, ids);
    const auto meshIds = index(meshes, ids);
    const auto materialIds = index(materials, ids);
    const auto textureIds = index(textures, ids);
    const auto skeletonIds = index(skeletons, ids);
    const auto skinIds = index(skins, ids);
    index(animations, ids);
    worldTransforms(*this);

    for (const auto& node : nodes) {
        if ((node.mesh && !meshIds.contains(*node.mesh)) ||
            (node.skin && (!node.mesh || !skinIds.contains(*node.skin) || skinIds.at(*node.skin)->mesh != node.mesh))) {
            reject(Kind::Scene, "Model node references a missing mesh or incompatible skin");
        }
    }
    for (const auto& texture : textures) {
        if (const auto* image = std::get_if<RgbaImage>(&texture.source);
            image && (!image->width || !image->height || std::uint64_t(image->width) * image->height != image->pixels.size())) {
            reject(Kind::Texture, "Model texture dimensions disagree with its pixels");
        }
    }
    for (const auto& material : materials) {
        if (!unit(material.color.x) || !unit(material.color.y) || !unit(material.color.z) ||
            !unit(material.opacity) || !unit(material.alphaCutoff) || !unit(material.metallic) ||
            !unit(material.roughness) || !finite(material.emissive) ||
            material.emissive.x < 0 || material.emissive.y < 0 || material.emissive.z < 0) {
            reject(Kind::Material, "Model material has an invalid colour or factor");
        }
        for (const auto texture : {material.baseColorTexture, material.normalTexture}) {
            if (texture && !textureIds.contains(*texture)) {
                reject(Kind::Texture, "Model material references a missing texture");
            }
        }
    }
    std::unordered_map<Id, std::unordered_set<Id>> vertexIds;
    for (const auto& mesh : meshes) {
        const auto vertices = index(mesh.vertices, ids);
        const auto edges = index(mesh.edges, ids);
        const auto projections = index(mesh.projections, ids);
        index(mesh.faces, ids);
        auto& members = vertexIds[mesh.id];
        for (const auto& vertex : mesh.vertices) {
            if (!finite(vertex.position)) {
                reject(Kind::Coordinate, "Model vertex contains a nonfinite position");
            }
            members.insert(vertex.id);
        }
        for (const auto& edge : mesh.edges) {
            if (!vertices.contains(edge.a) || !vertices.contains(edge.b)) {
                reject(Kind::Index, "Model edge references a missing vertex");
            }
        }
        for (const auto& projection : mesh.projections) {
            if (!std::ranges::all_of(projection.vertices, [&](auto id) { return vertices.contains(id); })) {
                reject(Kind::Texture, "Model texture projection references a missing vertex");
            }
        }
        for (const auto& face : mesh.faces) {
            index(face.corners, ids);
            if (face.corners.size() < 3 || (face.material && !materialIds.contains(*face.material)) ||
                (face.textureProjection && !projections.contains(*face.textureProjection))) {
                reject(Kind::Primitive, "Model face has an incomplete loop, material or texture projection");
            }
            for (std::size_t i = 0; i < face.corners.size(); ++i) {
                const auto& corner = face.corners[i];
                const auto next = face.corners[(i + 1) % face.corners.size()].vertex;
                if (!vertices.contains(corner.vertex) || !edges.contains(corner.edge)) {
                    reject(Kind::Index, "Model corner references a missing vertex or edge");
                }
                const auto& edge = *edges.at(corner.edge);
                if (!((edge.a == corner.vertex && edge.b == next) || (edge.b == corner.vertex && edge.a == next))) {
                    reject(Kind::Index, "Model corner edge does not join its next vertex");
                }
                if ((corner.uv && !finite(*corner.uv)) || (corner.normal && !finite(*corner.normal)) ||
                    (corner.color && (!unit(corner.color->x) || !unit(corner.color->y) ||
                                      !unit(corner.color->z) || !unit(corner.color->w)))) {
                    reject(Kind::Accessor, "Model corner has an invalid attribute");
                }
            }
            if (face.corners.size() > 3) {
                triangulate(mesh, face);
            }
        }
    }
    std::unordered_map<Id, std::unordered_set<Id>> jointIds;
    for (const auto& skeleton : skeletons) {
        index(skeleton.joints, ids);
        auto& members = jointIds[skeleton.id];
        for (const auto& joint : skeleton.joints) {
            if (!nodeIds.contains(joint.node) || !finite(joint.inverseBind)) {
                reject(Kind::Skin, "Model joint has a missing node or invalid inverse bind");
            }
            members.insert(joint.id);
        }
    }
    for (const auto& skin : skins) {
        if (!meshIds.contains(skin.mesh) || !skeletonIds.contains(skin.skeleton)) {
            reject(Kind::Skin, "Model skin references a missing mesh or skeleton");
        }
        for (const auto& weight : skin.weights) {
            if (!vertexIds[skin.mesh].contains(weight.vertex) || !jointIds[skin.skeleton].contains(weight.joint) ||
                !unit(weight.weight)) {
                reject(Kind::Skin, "Model skin has an invalid vertex influence");
            }
        }
    }
    for (const auto& animation : animations) {
        if (animation.duration && (!std::isfinite(*animation.duration) || *animation.duration < 0)) {
            reject(Kind::Scene, "Animation duration must be finite and nonnegative");
        }
        for (const auto& track : animation.tracks) {
            if (!nodeIds.contains(track.node)) {
                reject(Kind::Scene, "Model animation track references a missing node");
            }
            auto previous = -1.0;
            for (const auto& key : track.keys) {
                if (!std::isfinite(key.time) || key.time < 0 || key.time <= previous ||
                    (animation.duration && key.time > *animation.duration) ||
                    !finite(key.value) || !finite(key.inTangent) || !finite(key.outTangent)) {
                    reject(Kind::Scene, "Model animation key is nonfinite or out of order");
                }
                previous = key.time;
            }
        }
    }
}

std::vector<std::array<std::size_t, 3>> triangulate(const model::Mesh& mesh, const model::Face& face) {
    if (face.corners.size() < 3) {
        reject(Kind::Primitive, "Model face requires at least three corners");
    }
    if (face.corners.size() == 3) {
        return {{0, 1, 2}};
    }
    std::unordered_map<Id, math::Vec3> vertices;
    for (const auto& vertex : mesh.vertices) {
        vertices.emplace(vertex.id, vertex.position);
    }
    std::vector<math::Vec3> positions;
    positions.reserve(face.corners.size());
    for (const auto& corner : face.corners) {
        positions.push_back(vertices.at(corner.vertex));
    }
    // Pick the projection with the largest area. Work in double precision
    // relative to the first vertex to avoid amplifying translations.
    std::array<double, 3> normal{};
    const auto origin = positions.front();
    for (std::size_t i = 1; i + 1 < positions.size(); ++i) {
        const auto a = positions[i] - origin;
        const auto b = positions[i + 1] - origin;
        normal[0] += double(a.y) * b.z - double(a.z) * b.y;
        normal[1] += double(a.z) * b.x - double(a.x) * b.z;
        normal[2] += double(a.x) * b.y - double(a.y) * b.x;
    }
    const auto axis = std::ranges::max_element(normal, {}, [](double value) {
        return std::abs(value);
    }) - normal.begin();
    if (normal[axis] == 0) {
        reject(Kind::Primitive, "Model polygon has zero projected area");
    }
    const auto direction = normal[axis] > 0 ? 1 : -1;
    std::vector<Point> points;
    for (const auto& p : positions) {
        switch (axis) {
        case 0: points.push_back({p.y, p.z}); break;
        case 1: points.push_back({p.z, p.x}); break;
        default: points.push_back({p.x, p.y}); break;
        }
    }
    const auto count = points.size();
    for (std::size_t a = 0; a < count; ++a) {
        const auto b = (a + 1) % count;
        for (auto c = a + 2; c < count; ++c) {
            const auto d = (c + 1) % count;
            if (d != a && intersects(points[a], points[b], points[c], points[d])) {
                reject(Kind::Primitive, "Model polygon self-intersects in its dominant projection");
            }
        }
    }

    std::vector<std::size_t> loop(count);
    std::iota(loop.begin(), loop.end(), 0);
    std::vector<std::array<std::size_t, 3>> triangles;
    while (loop.size() > 3) {
        const auto ear = [&](auto i) {
            const auto prev = loop[(i + loop.size() - 1) % loop.size()];
            const auto next = loop[(i + 1) % loop.size()];
            const auto at = loop[i];
            if (direction * cross(points[prev], points[at], points[next]) <= 0) {
                return false;
            }
            for (const auto j : loop) {
                if (j != prev && j != at && j != next &&
                    direction * cross(points[prev], points[at], points[j]) >= 0 &&
                    direction * cross(points[at], points[next], points[j]) >= 0 &&
                    direction * cross(points[next], points[prev], points[j]) >= 0) {
                    return false;
                }
            }
            triangles.push_back({prev, at, next});
            return true;
        };
        std::size_t i = 0;
        while (i < loop.size() && !ear(i)) {
            ++i;
        }
        if (i == loop.size()) {
            reject(Kind::Primitive, "Model polygon cannot be triangulated without losing corners");
        }
        loop.erase(loop.begin() + i);
    }
    triangles.push_back({loop[0], loop[1], loop[2]});
    return triangles;
}

}
