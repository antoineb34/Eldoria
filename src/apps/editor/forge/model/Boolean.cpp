#include "model/ModelOperations.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <span>
#include <unordered_map>

#include "session/Validation.h"

namespace eld::forge {
namespace {
using namespace graphics::model;

struct Plane {
    math::Vec3 normal;
    math::Vec3 point;

    double distance(math::Vec3 value) const {
        return double(normal.x) * (double(value.x) - point.x) +
               double(normal.y) * (double(value.y) - point.y) +
               double(normal.z) * (double(value.z) - point.z);
    }
};

struct Polygon {
    std::vector<math::Vec3> loop;
    Plane plane;
    std::optional<Id> material;
    Shading shading;
    std::optional<std::uint8_t> priority;
};

[[noreturn]] void reject(const char* message) {
    throw ForgeError(ErrorKind::Operation, message);
}

struct Solid {
    Id mesh;
    Id node;
    std::vector<Polygon> faces;
    std::vector<math::Vec3> vertices;
};

using EdgeCounts = std::map<std::pair<Id, Id>, std::pair<int, unsigned>>;

void visitEdge(EdgeCounts& counts, Id a, Id b) {
    if (a == b) {
        reject("Boolean surface contains a collapsed edge");
    }
    auto& [direction, count] = counts[std::minmax(a, b)];
    direction += a < b ? 1 : -1;
    ++count;
}

void requireClosed(const EdgeCounts& edges) {
    if (edges.empty() || !std::ranges::all_of(edges, [](const auto& entry) {
        return entry.second.first == 0 && entry.second.second == 2;
    })) {
        reject("Boolean requires a closed, consistently oriented manifold surface");
    }
}

math::Vec3 areaNormal(std::span<const math::Vec3> loop) {
    math::Vec3 normal{};
    for (std::size_t i = 1; i + 1 < loop.size(); ++i) {
        normal = normal + (loop[i] - loop.front()).cross(loop[i + 1] - loop.front());
    }
    return normal;
}

Solid prepare(ModelDraft& draft, const NamedGeometry& operand, const std::unordered_map<Id, math::Mat4>& world) {
    const auto& mesh = meshFor(draft, operand);
    const auto& document = draft.document;
    const auto refersTo = [&](const Node& node) { return node.mesh == mesh.id; };
    const auto node = std::ranges::find_if(document.nodes, refersTo);
    if (node == document.nodes.end() || node->parent || node->skin ||
        std::ranges::count_if(document.nodes, refersTo) != 1 ||
        std::ranges::any_of(document.nodes, [&](const Node& other) { return other.parent == node->id; })) {
        reject("Boolean operands require one independent root node per mesh");
    }
    if (std::ranges::any_of(document.skeletons, [&](const auto& skeleton) {
        return std::ranges::any_of(skeleton.joints, [&](const auto& joint) { return joint.node == node->id; });
    }) || std::ranges::any_of(document.animations, [&](const auto& clip) {
        return std::ranges::any_of(clip.tracks, [&](const auto& track) { return track.node == node->id; });
    })) {
        reject("Boolean cannot replace a node used by a skeleton or animation");
    }
    requireIndependentTopology(document, mesh);
    if (!mesh.projections.empty() || std::ranges::any_of(mesh.edges, [](const auto& edge) {
        return edge.sharp || edge.seam;
    })) {
        reject("Boolean requires geometry without projections or annotated edges");
    }

    Solid result{mesh.id, node->id, {}, {}};
    EdgeCounts edges;
    std::unordered_map<Id, math::Vec3> points;
    const auto& transform = world.at(node->id);
    const math::Vec3 x{transform.m[0][0], transform.m[0][1], transform.m[0][2]};
    const math::Vec3 y{transform.m[1][0], transform.m[1][1], transform.m[1][2]};
    const math::Vec3 z{transform.m[2][0], transform.m[2][1], transform.m[2][2]};
    const auto orientation = x.dot(y.cross(z));
    if (!std::isfinite(orientation) || orientation == 0) {
        reject("Boolean operand has a singular transform");
    }
    for (const auto& vertex : mesh.vertices) {
        if (vertex.nativeGroup) {
            reject("Boolean cannot split native animation groups");
        }
        const auto position = transform.transformPoint(vertex.position);
        points.emplace(vertex.id, position);
        result.vertices.push_back(position);
    }

    std::set<Id> usedVertices;
    std::set<Id> usedEdges;
    for (const auto& face : mesh.faces) {
        const auto* material = face.material ? &materialFor(draft, *face.material) : nullptr;
        if (face.nativeGroup || (material && (material->baseColorTexture || material->normalTexture))) {
            reject("Boolean supports solid face materials without native animation groups");
        }
        Polygon polygon{.material = face.material, .shading = face.shading, .priority = face.nativePriority};
        for (std::size_t i = 0; i < face.corners.size(); ++i) {
            const auto& corner = face.corners[i];
            if (corner.color || corner.uv || corner.normal) {
                reject("Boolean requires explicit removal of unsupported per-corner attributes");
            }
            const auto next = face.corners[(i + 1) % face.corners.size()].vertex;
            visitEdge(edges, corner.vertex, next);
            polygon.loop.push_back(points.at(corner.vertex));
            usedVertices.insert(corner.vertex);
            usedEdges.insert(corner.edge);
        }
        if (orientation < 0) {
            std::ranges::reverse(polygon.loop);
        }
        const auto normal = areaNormal(polygon.loop);
        if (!(normal.length() > 0) || !std::isfinite(normal.length())) {
            reject("Boolean operand contains a degenerate face");
        }
        polygon.plane = {normal.normalized(), polygon.loop.front()};
        result.faces.push_back(std::move(polygon));
    }
    if (usedVertices.size() != mesh.vertices.size() || usedEdges.size() != mesh.edges.size()) {
        reject("Boolean operands cannot contain loose geometry");
    }
    requireClosed(edges);
    return result;
}

double tolerance(const Solid& first, const Solid& second) {
    auto precision = [](const Solid& solid) {
        double scale = 1;
        for (const auto v : solid.vertices) {
            scale = std::max({scale, std::abs(double(v.x)), std::abs(double(v.y)), std::abs(double(v.z))});
        }
        return scale;
    };
    return std::max(precision(first), precision(second)) * 4 * std::numeric_limits<float>::epsilon();
}

void requireConvex(const Solid& solid, double epsilon) {
    for (const auto& face : solid.faces) {
        if (!std::ranges::any_of(solid.vertices, [&](auto position) { return face.plane.distance(position) < -epsilon; }) ||
            std::ranges::any_of(face.loop, [&](auto position) { return std::abs(face.plane.distance(position)) > epsilon; }) ||
            std::ranges::any_of(solid.vertices, [&](auto position) { return face.plane.distance(position) > epsilon; })) {
            reject("Boolean operands must be planar-faced convex solids with outward winding");
        }
    }
}

std::pair<std::vector<math::Vec3>, std::vector<math::Vec3>> split(
    std::span<const math::Vec3> polygon, const Plane& plane, double epsilon
) {
    std::vector<math::Vec3> inside, outside;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const auto a = polygon[i];
        const auto b = polygon[(i + 1) % polygon.size()];
        const auto from = plane.distance(a);
        const auto to = plane.distance(b);
        if (from <= epsilon) {
            inside.push_back(a);
        }
        if (from >= -epsilon) {
            outside.push_back(a);
        }
        if ((from < -epsilon && to > epsilon) || (from > epsilon && to < -epsilon)) {
            const auto t = from / (from - to);
            const math::Vec3 hit{float(std::lerp(double(a.x), double(b.x), t)),
                float(std::lerp(double(a.y), double(b.y), t)), float(std::lerp(double(a.z), double(b.z), t))};
            inside.push_back(hit);
            outside.push_back(hit);
        }
    }
    return {std::move(inside), std::move(outside)};
}

bool surfaced(std::span<const math::Vec3> loop, double epsilon) {
    return loop.size() >= 3 && areaNormal(loop).length() > epsilon * epsilon;
}

void clip(const Solid& from, const Solid& against, BooleanKind kind, bool first,
          double epsilon, std::vector<Polygon>& result) {
    const bool keepOutside = kind == BooleanKind::Union || (kind == BooleanKind::Difference && first);
    const bool reverse = kind == BooleanKind::Difference && !first;
    for (const auto& face : from.faces) {
        const auto append = [&](std::vector<math::Vec3> polygon) {
            if (surfaced(polygon, epsilon)) {
                if (reverse) {
                    std::ranges::reverse(polygon);
                }
                result.push_back({std::move(polygon), face.plane, face.material, face.shading, face.priority});
            }
        };
        auto inside = face.loop;
        std::optional<bool> codirected;
        for (const auto& other : against.faces) {
            if (std::ranges::all_of(inside, [&](auto point) {
                return std::abs(other.plane.distance(point)) <= epsilon;
            })) {
                codirected = face.plane.normal.dot(other.plane.normal) > 0;
                continue;
            }
            auto [contained, outside] = split(inside, other.plane, epsilon);
            if (keepOutside) {
                append(std::move(outside));
            }
            inside = std::move(contained);
            if (!surfaced(inside, epsilon)) {
                break;
            }
        }
        const bool keepInside = kind == BooleanKind::Intersection ? (!codirected || (first && *codirected)) :
            kind == BooleanKind::Union ? (first && codirected.value_or(false)) :
            first ? (codirected && !*codirected) : !codirected;
        if (keepInside) {
            append(std::move(inside));
        }
    }
}

double distanceSquared(math::Vec3 a, math::Vec3 b) {
    const double x = double(a.x) - b.x, y = double(a.y) - b.y, z = double(a.z) - b.z;
    return x*x + y*y + z*z;
}

Mesh assemble(graphics::ModelDocument& document, std::string name, const std::vector<Polygon>& polygons,
              double epsilon) {
    Mesh mesh{.id = document.allocateId(), .name = std::move(name)};
    std::vector<std::pair<const Polygon*, std::vector<std::size_t>>> loops;
    const auto epsilonSquared = epsilon * epsilon;
    for (const auto& polygon : polygons) {
        std::vector<std::size_t> loop;
        for (const auto& position : polygon.loop) {
            const auto vertex = std::ranges::find_if(mesh.vertices, [&](const auto& existing) {
                return distanceSquared(existing.position, position) <= epsilonSquared;
            });
            const auto index = std::size_t(vertex - mesh.vertices.begin());
            if (vertex == mesh.vertices.end()) {
                mesh.vertices.push_back({document.allocateId(), position});
            }
            if (loop.empty() || loop.back() != index) {
                loop.push_back(index);
            }
        }
        if (!loop.empty() && loop.front() == loop.back()) {
            loop.pop_back();
        }
        if (loop.size() >= 3) {
            loops.emplace_back(&polygon, std::move(loop));
        }
    }
    EdgeCounts edges;
    for (const auto& [polygon, loop] : loops) {
        Face face{.id = document.allocateId(), .material = polygon->material, .shading = polygon->shading,
            .nativePriority = polygon->priority};
        for (std::size_t i = 0; i < loop.size(); ++i) {
            const auto a = loop[i], b = loop[(i + 1) % loop.size()];
            const auto start = mesh.vertices[a].position;
            const auto end = mesh.vertices[b].position;
            const double x = double(end.x) - start.x, y = double(end.y) - start.y, z = double(end.z) - start.z;
            const auto length = x*x + y*y + z*z;
            std::vector<std::pair<double, Id>> segment{{0, mesh.vertices[a].id}};
            for (std::size_t j = 0; j < mesh.vertices.size(); ++j) {
                if (j == a || j == b) {
                    continue;
                }
                const auto point = mesh.vertices[j].position;
                const double dx = double(point.x) - start.x, dy = double(point.y) - start.y, dz = double(point.z) - start.z;
                const auto t = (x*dx + y*dy + z*dz) / length;
                const auto residual = (dx - t*x)*(dx - t*x) + (dy - t*y)*(dy - t*y) + (dz - t*z)*(dz - t*z);
                if (t > 0 && t < 1 && residual <= epsilonSquared) {
                    segment.emplace_back(t, mesh.vertices[j].id);
                }
            }
            std::ranges::sort(segment);
            for (const auto& [_, id] : segment) {
                face.corners.push_back({document.allocateId(), id, 0});
            }
        }
        for (std::size_t i = 0; i < face.corners.size(); ++i) {
            visitEdge(edges, face.corners[i].vertex, face.corners[(i + 1) % face.corners.size()].vertex);
        }
        mesh.faces.push_back(std::move(face));
    }
    if (!mesh.faces.empty()) {
        requireClosed(edges);
    }
    std::set<Id> used;
    for (const auto& face : mesh.faces) {
        for (const auto& corner : face.corners) {
            used.insert(corner.vertex);
        }
    }
    std::erase_if(mesh.vertices, [&](const auto& vertex) { return !used.contains(vertex.id); });
    connectFaces(document, mesh);
    return mesh;
}

}

void apply(ModelDraft& draft, const BooleanModel& command) {
    auto& document = draft.document;
    if (command.name.empty() || std::ranges::any_of(document.meshes, [&](const auto& mesh) { return mesh.name == command.name; })) {
        reject("Boolean result requires a unique mesh name");
    }
    const auto world = worldTransforms(document);
    const auto first = prepare(draft, command.first, world);
    const auto second = prepare(draft, command.second, world);
    if (first.mesh == second.mesh) {
        reject("Boolean operands must be different meshes");
    }
    const auto epsilon = tolerance(first, second);
    requireConvex(first, epsilon);
    requireConvex(second, epsilon);

    std::vector<Polygon> polygons;
    clip(first, second, command.kind, true, epsilon, polygons);
    clip(second, first, command.kind, false, epsilon, polygons);
    auto result = assemble(document, command.name, polygons, epsilon);
    if (!command.keepInputs) {
        std::erase_if(document.meshes, [&](const auto& mesh) { return mesh.id == first.mesh || mesh.id == second.mesh; });
        std::erase_if(document.nodes, [&](const auto& node) { return node.id == first.node || node.id == second.node; });
        std::erase_if(draft.selections, [&](const auto& named) {
            return named.second.mesh == first.mesh || named.second.mesh == second.mesh;
        });
    }
    document.nodes.push_back({.id = document.allocateId(), .name = result.name, .mesh = result.id});
    document.meshes.push_back(std::move(result));
}

}
