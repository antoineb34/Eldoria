#include "model/ModelOperations.h"

#include <algorithm>
#include <unordered_map>

#include "session/Validation.h"

namespace eld::forge {
namespace {
using namespace graphics::model;

math::Vec3 unit(math::Vec3 normal) {
    const auto length = normal.length();
    if (length <= 0 || !std::isfinite(length)) {
        throw ForgeError(ErrorKind::Operation, "Cannot calculate a normal for degenerate geometry");
    }
    return normal * (1 / length);
}
}

void apply(ModelDraft& draft, const FlipFaceNormals& command) {
    const auto& selection = selectionFor(draft, command.selection, true);
    auto& mesh = meshFor(draft, selection.mesh);
    for (auto* face : selectedFaces(mesh, selection)) {
        reverseFace(*face);
        for (auto& corner : face->corners) {
            if (corner.normal) {
                corner.normal = *corner.normal * -1;
            }
        }
    }
    connectFaces(draft.document, mesh);
}

void apply(ModelDraft& draft, const RecalculateFaceNormals& command) {
    const auto& selection = selectionFor(draft, command.selection, true);
    auto& mesh = meshFor(draft, selection.mesh);
    std::unordered_map<Id, math::Vec3> points;
    std::unordered_map<Id, math::Vec3> smooth;
    std::unordered_map<Id, math::Vec3> normals;
    for (const auto& vertex : mesh.vertices) {
        points.emplace(vertex.id, vertex.position);
    }
    for (const auto& face : mesh.faces) {
        math::Vec3 normal{};
        for (const auto& triangle : graphics::triangulate(mesh, face)) {
            const auto a = points.at(face.corners[triangle[0]].vertex);
            const auto b = points.at(face.corners[triangle[1]].vertex);
            const auto c = points.at(face.corners[triangle[2]].vertex);
            normal = normal + (b - a).cross(c - a);
        }
        normals.emplace(face.id, normal);
        if (face.shading == Shading::Smooth) {
            for (const auto& corner : face.corners) {
                smooth[corner.vertex] = smooth[corner.vertex] + normal;
            }
        }
    }
    for (auto* face : selectedFaces(mesh, selection)) {
        for (auto& corner : face->corners) {
            corner.normal = unit(face->shading == Shading::Smooth ? smooth.at(corner.vertex) : normals.at(face->id));
        }
    }
}

void apply(ModelDraft& draft, const DuplicateModelMesh& command) {
    auto& document = draft.document;
    if (command.name.empty() || std::ranges::any_of(document.meshes, [&](const auto& mesh) { return mesh.name == command.name; })) {
        throw ForgeError(ErrorKind::Operation, "Duplicated mesh requires a unique name");
    }
    auto copy = meshFor(draft, command.mesh);
    requireIndependentTopology(document, copy);
    copy.id = document.allocateId();
    copy.name = command.name;
    std::unordered_map<Id, Id> newIds;
    const auto reassign = [&](Id& id) {
        const auto next = document.allocateId();
        newIds.emplace(id, next);
        id = next;
    };
    for (auto& vertex : copy.vertices) {
        reassign(vertex.id);
    }
    for (auto& edge : copy.edges) {
        reassign(edge.id);
        edge.a = newIds.at(edge.a);
        edge.b = newIds.at(edge.b);
    }
    for (auto& projection : copy.projections) {
        reassign(projection.id);
        for (auto& vertex : projection.vertices) {
            vertex = newIds.at(vertex);
        }
    }
    for (auto& face : copy.faces) {
        reassign(face.id);
        if (face.textureProjection) {
            face.textureProjection = newIds.at(*face.textureProjection);
        }
        for (auto& corner : face.corners) {
            reassign(corner.id);
            corner.vertex = newIds.at(corner.vertex);
            corner.edge = newIds.at(corner.edge);
        }
    }
    document.nodes.push_back({.id = document.allocateId(), .name = copy.name, .mesh = copy.id});
    document.meshes.push_back(std::move(copy));
}

}
