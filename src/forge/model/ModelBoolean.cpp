#include "ModelBoolean.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <set>

#include "model/ModelTransforms.h"
#include "session/Validation.h"

namespace eld::forge {
namespace {

namespace doc = graphics::model_document;
using Id = graphics::ModelElementId;
using Point = std::array<float, 3>;
using Cell = std::array<std::size_t, 3>;
using Coordinates = std::array<std::vector<float>, 3>;
using Operation = model_command::SolidOperation;

[[noreturn]] void invalid(const char* message) { throw ForgeError(ErrorKind::Operation, message); }

struct Box {
    Point low, high;
    std::array<const doc::Face*, 6> surfaces{};
};

Box extractBox(const graphics::ModelDocument& document, Id node,
               const math::Mat4& transform) {
    const auto& object = document.nodes.at(node);
    if (!object.mesh) invalid("Boolean requires a node with solid mesh geometry");
    const auto& mesh = document.meshes.at(*object.mesh);
    if (mesh.vertices.size() != 8 || mesh.edges.size() != 12 || mesh.faces.size() != 6 || !mesh.projections.empty() ||
        std::ranges::any_of(document.skins, [&](const auto& entry) { return entry.second.mesh == *object.mesh; })) {
        invalid("Boolean currently requires two unweighted axis-aligned box solids");
    }
    const float infinity = std::numeric_limits<float>::infinity();
    Box box{.low = {infinity,infinity,infinity}, .high = {-infinity,-infinity,-infinity}};
    std::map<Id, Point> positions;
    for (const auto& [id, vertex] : mesh.vertices) {
        const auto p = graphics::transformed(transform, vertex.position);
        if (vertex.deformationGroup || !std::ranges::all_of(p, [](double c) {
            return std::isfinite(c) && std::abs(c) <= std::numeric_limits<float>::max();
        })) invalid("Boolean vertices must be finite and unbound");
        const Point coordinate{static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
        for (unsigned axis = 0; axis < 3; ++axis) {
            box.low[axis] = std::min(box.low[axis], coordinate[axis]);
            box.high[axis] = std::max(box.high[axis], coordinate[axis]);
        }
        positions.emplace(id, coordinate);
    }
    std::set<Point> unique;
    for (const auto& [id, position] : positions) {
        for (unsigned axis = 0; axis < 3; ++axis) {
            if (box.low[axis] == box.high[axis] || (position[axis] != box.low[axis] && position[axis] != box.high[axis])) {
                invalid("Boolean input is not an axis-aligned box");
            }
        }
        if (!unique.insert(position).second) invalid("Boolean box requires eight unique corners");
    }

    for (const auto& [id, edge] : mesh.edges) {
        if (edge.sharp || edge.seam || mesh.facesUsing(id).size() != 2) {
            invalid("Boolean box must be closed with no explicit edge attributes");
        }
    }
    const bool reflected = graphics::determinant(transform) < 0;
    for (const auto& [id, face] : mesh.faces) {
        if (face.corners.size() != 4 || face.deformationGroup || face.shading == doc::Shading::Authored ||
            (face.material && document.materials.at(*face.material).baseColorTexture) ||
            std::ranges::any_of(face.corners, [](const auto& c) { return c.uv || c.color || c.normal; })) {
            invalid("Boolean faces require plain untextured quad surfaces");
        }
        std::array<Point, 4> corners{};
        std::set<Id> ids;
        for (unsigned i = 0; i < 4; ++i) {
            const auto id = face.corners[i].vertex;
            if (!ids.insert(id).second) invalid("Boolean box has a repeated corner");
            corners[i] = positions.at(id);
        }
        unsigned faceAxis = 3;
        for (unsigned axis = 0; axis < 3; ++axis) {
            if (std::ranges::all_of(corners, [&](const Point& p) { return p[axis] == corners[0][axis]; })) {
                faceAxis = axis;
            }
        }
        if (faceAxis == 3) invalid("Boolean box has a face outside its coordinate planes");
        const auto u = (faceAxis + 1) % 3, v = (faceAxis + 2) % 3;
        for (unsigned i = 0; i < 4; ++i) {
            const auto& a = corners[i];
            const auto& b = corners[(i + 1) % 4];
            if ((a[u] == b[u]) == (a[v] == b[v])) invalid("Boolean box has intersecting or collapsed face edges");
        }
        const bool high = corners[0][faceAxis] == box.high[faceAxis];
        const double winding = (double(corners[1][u]) - corners[0][u]) * (double(corners[2][v]) - corners[1][v]) -
                               (double(corners[1][v]) - corners[0][v]) * (double(corners[2][u]) - corners[1][u]);
        if (((winding > 0) != reflected) != high || box.surfaces[2 * faceAxis + high]) {
            invalid("Boolean box faces must form one outward-oriented solid");
        }
        box.surfaces[2 * faceAxis + high] = &face;
    }
    return box;
}

bool inside(const Box& box, const Coordinates& coordinates, Cell cell) {
    for (unsigned axis = 0; axis < 3; ++axis) {
        if (coordinates[axis][cell[axis]] < box.low[axis] || coordinates[axis][cell[axis] + 1] > box.high[axis]) {
            return false;
        }
    }
    return true;
}

const doc::Face* surface(const Box& box, const Coordinates& grid, Cell cell, unsigned axis,
                         bool high, bool reversed) {
    const float plane = grid[axis][cell[axis] + high];
    const bool ownHigh = high != reversed;
    if (plane != (ownHigh ? box.high[axis] : box.low[axis])) return nullptr;
    for (unsigned other = 0; other < 3; ++other) {
        if (other != axis && (grid[other][cell[other]] < box.low[other] ||
                              grid[other][cell[other] + 1] > box.high[other])) {
            return nullptr;
        }
    }
    return box.surfaces[2 * axis + ownHigh];
}

void requireManifold(const doc::Mesh& mesh) {
    for (const auto& [id, edge] : mesh.edges) {
        if (mesh.facesUsing(id).size() != 2) invalid("Boolean result would create a nonmanifold edge");
    }
    for (const auto& [id, vertex] : mesh.vertices) {
        const auto incident = mesh.facesAt(id);
        std::set<Id> pending(incident.begin(), incident.end());
        std::vector<Id> visited{incident.front()};
        pending.erase(visited.front());
        for (std::size_t i = 0; i < visited.size(); ++i) {
            const auto& face = mesh.faces.at(visited[i]);
            for (const auto& corner : face.corners) {
                const auto& edge = mesh.edges.at(corner.edge);
                if (edge.a == id || edge.b == id) {
                    for (const auto neighbor : mesh.facesUsing(corner.edge)) {
                        if (pending.erase(neighbor)) visited.push_back(neighbor);
                    }
                }
            }
        }
        if (!pending.empty()) invalid("Boolean result would join solids at a single point");
    }
}

}

ModelCommandResult combineBoxSolids(graphics::ModelDocument& document, Id first, Id second, Operation op) {
    if (first == second) invalid("Boolean requires two distinct solids");
    const auto transforms = document.worldTransforms();
    const auto a = extractBox(document, first, transforms.at(first));
    const auto b = extractBox(document, second, transforms.at(second));
    Coordinates coordinates;
    for (unsigned axis = 0; axis < 3; ++axis) {
        auto& values = coordinates[axis];
        values = {a.low[axis], a.high[axis], b.low[axis], b.high[axis]};
        std::ranges::sort(values);
        values.erase(std::unique(values.begin(), values.end()), values.end());
    }
    std::set<Cell> occupied;
    for (std::size_t x = 0; x + 1 < coordinates[0].size(); ++x) {
        for (std::size_t y = 0; y + 1 < coordinates[1].size(); ++y) {
            for (std::size_t z = 0; z + 1 < coordinates[2].size(); ++z) {
                const Cell cell{x, y, z};
                const bool inA = inside(a, coordinates, cell), inB = inside(b, coordinates, cell);
                bool keep = false;
                switch (op) {
                    case Operation::Union: keep = inA || inB; break;
                    case Operation::Difference: keep = inA && !inB; break;
                    case Operation::Intersection: keep = inA && inB; break;
                    default: invalid("Unknown solid Boolean operation");
                }
                if (keep) occupied.insert(cell);
            }
        }
    }

    const auto meshId = document.allocateId();
    auto& mesh = document.meshes[meshId];
    std::map<Cell, Id> vertices;
    for (const auto& cell : occupied) {
        for (unsigned axis = 0; axis < 3; ++axis) {
            for (bool high : {false, true}) {
                auto neighbor = cell;
                if (high) {
                    ++neighbor[axis];
                } else if (neighbor[axis]) {
                    --neighbor[axis];
                } else {
                    neighbor[axis] = coordinates[axis].size();
                }
                if (occupied.contains(neighbor)) continue;
                auto point = cell;
                point[axis] += high;
                auto u = point, uv = point, v = point;
                ++u[(axis + 1) % 3];
                ++v[(axis + 2) % 3];
                ++uv[(axis + 1) % 3];
                ++uv[(axis + 2) % 3];
                const std::array loop = high ? std::array{point,u,uv,v} : std::array{point,v,uv,u};
                std::array<Id, 4> corners{};
                for (unsigned i = 0; i < 4; ++i) {
                    const auto [entry, inserted] = vertices.try_emplace(loop[i], 0);
                    if (inserted) {
                        const auto [x,y,z] = loop[i];
                        entry->second = document.allocateId();
                        mesh.vertices.emplace(entry->second, doc::Vertex{{
                            coordinates[0][x], coordinates[1][y], coordinates[2][z]}, {}});
                    }
                    corners[i] = entry->second;
                }
                const auto face = document.addFace(mesh, corners);
                auto& target = mesh.faces.at(face);
                auto* material = surface(a, coordinates, cell, axis, high, false);
                if (!material) material = surface(b, coordinates, cell, axis, high, op == Operation::Difference);
                if (material) {
                    target.material = material->material;
                    target.shading = material->shading;
                    target.sortPriority = material->sortPriority;
                }
            }
        }
    }
    document.rebuildEdges(mesh);
    requireManifold(mesh);
    const std::set original{*document.nodes.at(first).mesh, *document.nodes.at(second).mesh};
    document.nodes.at(first).mesh.reset();
    document.nodes.at(second).mesh.reset();
    for (const auto id : original) {
        if (std::ranges::none_of(document.nodes, [&](const auto& item) { return item.second.mesh == id; })) {
            document.meshes.erase(id);
        }
    }
    const auto nodeId = document.allocateId();
    document.nodes.emplace(nodeId, doc::Node{.mesh = meshId});
    return {.mesh = meshId, .node = nodeId, .createdMeshes = {meshId}, .createdNodes = {nodeId}};
}

}
