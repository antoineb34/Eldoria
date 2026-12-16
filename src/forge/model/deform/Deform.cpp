#include "model/ModelOperations.h"

#include <cmath>
#include <unordered_map>

#include "session/Validation.h"

namespace eld::forge {
namespace {

using namespace graphics::model;

math::Vec3 axialDeformation(math::Vec3 relative, const DeformGeometry& command) {
    std::array<double, 3> point{relative.x, relative.y, relative.z};
    auto& axial = point[command.axis];
    auto& first = point[(command.axis + 1) % 3];
    auto& second = point[(command.axis + 2) % 3];
    const auto parameter = axial * command.amount;
    switch (command.kind) {
    case DeformKind::Taper: {
        const auto scale = 1 + parameter;
        if (!(scale > 0)) {
            throw ForgeError(ErrorKind::Operation, "Taper would collapse or invert the mesh cross-section");
        }
        first *= scale;
        second *= scale;
        break;
    }
    case DeformKind::Twist: {
        const auto x = first, y = second;
        const auto sin = std::sin(parameter), cos = std::cos(parameter);
        first = x*cos - y*sin;
        second = x*sin + y*cos;
        break;
    }
    case DeformKind::Bend:
        if (command.amount != 0) {
            const auto radius = 1.0 / command.amount;
            const auto height = radius + first;
            axial = height * std::sin(parameter);
            const auto halfSine = std::sin(parameter * 0.5);
            first -= 2 * height * halfSine * halfSine;
        }
        break;
    default: break;
    }
    return {float(point[0]), float(point[1]), float(point[2])};
}

}

void apply(ModelDraft& draft, const DeformGeometry& command) {
    if (!std::isfinite(command.amount) || command.axis > 2 ||
        (command.kind == DeformKind::Smooth && (command.amount < 0 || command.amount > 1))) {
        throw ForgeError(ErrorKind::Operation, "Invalid deformation axis or strength");
    }
    const auto& selection = selectionFor(draft, command.selection);
    auto& mesh = meshFor(draft, selection.mesh);
    const auto selected = selectedVertices(mesh, selection);
    std::unordered_map<Id, math::Vec3> original;
    math::Vec3 center{};
    for (const auto& vertex : mesh.vertices) {
        original.emplace(vertex.id, vertex.position);
        if (selected.contains(vertex.id)) {
            center = center + vertex.position;
        }
    }
    center = center * (1.0f / selected.size());
    std::unordered_map<Id, std::vector<Id>> neighbors;
    std::unordered_map<Id, math::Vec3> normals;
    if (command.kind == DeformKind::Smooth) {
        for (const auto& edge : mesh.edges) {
            if (edge.a != edge.b) {
                neighbors[edge.a].push_back(edge.b);
                neighbors[edge.b].push_back(edge.a);
            }
        }
    } else if (command.kind == DeformKind::Inflate) {
        for (const auto& face : mesh.faces) {
            for (const auto& triangle : graphics::triangulate(mesh, face)) {
                const auto a = face.corners[triangle[0]].vertex;
                const auto b = face.corners[triangle[1]].vertex;
                const auto c = face.corners[triangle[2]].vertex;
                const auto weighted = (original.at(b) - original.at(a)).cross(original.at(c) - original.at(a));
                normals[a] = normals[a] + weighted;
                normals[b] = normals[b] + weighted;
                normals[c] = normals[c] + weighted;
            }
        }
    }
    for (auto& vertex : mesh.vertices) {
        if (!selected.contains(vertex.id)) {
            continue;
        }
        if (command.kind == DeformKind::Smooth) {
            const auto found = neighbors.find(vertex.id);
            if (found != neighbors.end() && !found->second.empty()) {
                math::Vec3 total{};
                for (const auto other : found->second) {
                    total = total + original.at(other);
                }
                const auto average = total * (1.0f / found->second.size());
                vertex.position = vertex.position + (average - vertex.position) * command.amount;
            }
        } else if (command.kind == DeformKind::Inflate) {
            const auto found = normals.find(vertex.id);
            if (found != normals.end()) {
                vertex.position = vertex.position + found->second.normalized() * command.amount;
            }
        } else {
            vertex.position = center + axialDeformation(vertex.position - center, command);
        }
    }
}

}
