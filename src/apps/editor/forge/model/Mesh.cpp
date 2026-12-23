#include "model/ModelOperations.h"

#include <algorithm>
#include <iterator>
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

Node& singleNode(graphics::ModelDocument& document, Id mesh) {
    auto node = std::ranges::find_if(document.nodes, [&](const auto& value) { return value.mesh == mesh; });
    if (node == document.nodes.end() ||
        std::ranges::count_if(document.nodes, [&](const auto& value) { return value.mesh == mesh; }) != 1) {
        throw ForgeError(ErrorKind::Operation, "Mesh duplication, separation and merge require one node per operand");
    }
    return *node;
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
    const auto& node = singleNode(document, copy.id);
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
    document.nodes.push_back({.id = document.allocateId(), .name = copy.name, .parent = node.parent,
        .transform = node.transform, .mesh = copy.id});
    document.meshes.push_back(std::move(copy));
}
namespace {

bool sameTransform(const Transform& a, const Transform& b) {
    const auto first = a.matrix(), second = b.matrix();
    for (std::size_t i = 0; i < 4; ++i) {
        for (std::size_t j = 0; j < 4; ++j) {
            if (first.m[i][j] != second.m[i][j]) {
                return false;
            }
        }
    }
    return true;
}

void pruneComponents(ModelDraft& draft, const Mesh& mesh) {
    std::unordered_set<Id> faces, edges, vertices;
    for (const auto& face : mesh.faces) {
        faces.insert(face.id);
    }
    for (const auto& edge : mesh.edges) {
        edges.insert(edge.id);
    }
    for (const auto& vertex : mesh.vertices) {
        vertices.insert(vertex.id);
    }
    for (auto& [_, selection] : draft.selections) {
        if (selection.mesh == mesh.id) {
            const auto& retained = selection.kind == ElementKind::Face ? faces :
                selection.kind == ElementKind::Edge ? edges : vertices;
            std::erase_if(selection.ids, [&](const auto id) { return !retained.contains(id); });
        }
    }
}

}

void apply(ModelDraft& draft, const MergeModelMeshes& command) {
    auto& document = draft.document;
    auto& destination = meshFor(draft, command.destination);
    auto& source = meshFor(draft, command.source);
    if (destination.id == source.id) {
        throw ForgeError(ErrorKind::Operation, "Merge requires two different meshes");
    }
    requireIndependentTopology(document, destination);
    requireIndependentTopology(document, source);
    const auto& keep = singleNode(document, destination.id);
    const auto& remove = singleNode(document, source.id);
    if (keep.parent != remove.parent || !sameTransform(keep.transform, remove.transform) ||
        std::ranges::any_of(document.nodes, [&](const auto& node) { return node.parent == remove.id; })) {
        throw ForgeError(ErrorKind::Operation, "Merge requires sibling nodes with equal transforms and no children on the source");
    }
    const auto transfer = [](auto& to, auto& from) {
        to.insert(to.end(), std::make_move_iterator(from.begin()), std::make_move_iterator(from.end()));
    };
    transfer(destination.vertices, source.vertices);
    transfer(destination.edges, source.edges);
    transfer(destination.faces, source.faces);
    transfer(destination.projections, source.projections);
    for (auto& [_, selection] : draft.selections) {
        if (selection.mesh == source.id) {
            selection.mesh = destination.id;
        }
    }
    const auto removeMesh = source.id;
    const auto removeNode = remove.id;
    std::erase_if(document.meshes, [&](const auto& mesh) { return mesh.id == removeMesh; });
    std::erase_if(document.nodes, [&](const auto& node) { return node.id == removeNode; });
}

void apply(ModelDraft& draft, const SeparateModelFaces& command) {
    auto& document = draft.document;
    const auto& selection = selectionFor(draft, command.selection, true);
    auto& original = meshFor(draft, selection.mesh);
    requireIndependentTopology(document, original);
    const auto& node = singleNode(document, original.id);
    if (command.name.empty() || std::ranges::any_of(document.meshes, [&](const auto& mesh) { return mesh.name == command.name; })) {
        throw ForgeError(ErrorKind::Operation, "Separated mesh requires a unique name");
    }

    Mesh separated{.id = document.allocateId(), .name = command.name};
    std::unordered_set<Id> usedVertices, usedEdges, usedProjections;
    for (const auto* face : selectedFaces(original, selection)) {
        separated.faces.push_back(*face);
        for (const auto& corner : face->corners) {
            usedVertices.insert(corner.vertex);
            usedEdges.insert(corner.edge);
        }
        if (face->textureProjection) {
            usedProjections.insert(*face->textureProjection);
        }
    }
    for (const auto& projection : original.projections) {
        if (usedProjections.contains(projection.id)) {
            separated.projections.push_back(projection);
            usedVertices.insert(projection.vertices.begin(), projection.vertices.end());
        }
    }
    std::unordered_map<Id, Id> copies;
    const auto duplicate = [&](auto value, auto& list) {
        const auto before = value.id;
        value.id = document.allocateId();
        copies.emplace(before, value.id);
        list.push_back(value);
    };
    for (const auto& vertex : original.vertices) {
        if (usedVertices.contains(vertex.id)) {
            duplicate(vertex, separated.vertices);
        }
    }
    for (auto edge : original.edges) {
        if (usedEdges.contains(edge.id)) {
            edge.a = copies.at(edge.a);
            edge.b = copies.at(edge.b);
            duplicate(edge, separated.edges);
        }
    }
    for (auto& projection : separated.projections) {
        const auto before = projection.id;
        projection.id = document.allocateId();
        copies.emplace(before, projection.id);
        for (auto& vertex : projection.vertices) {
            vertex = copies.at(vertex);
        }
    }
    for (auto& face : separated.faces) {
        for (auto& corner : face.corners) {
            corner.vertex = copies.at(corner.vertex);
            corner.edge = copies.at(corner.edge);
        }
        if (face.textureProjection) {
            face.textureProjection = copies.at(*face.textureProjection);
        }
    }

    const auto movedFaces = selection.ids;
    std::erase_if(original.faces, [&](const auto& face) { return std::ranges::binary_search(movedFaces, face.id); });
    std::unordered_set<Id> retainedEdges, retainedProjections;
    for (const auto& face : original.faces) {
        for (const auto& corner : face.corners) {
            retainedEdges.insert(corner.edge);
        }
        if (face.textureProjection) {
            retainedProjections.insert(*face.textureProjection);
        }
    }
    std::erase_if(original.edges, [&](const auto& edge) { return usedEdges.contains(edge.id) && !retainedEdges.contains(edge.id); });
    std::erase_if(original.projections, [&](const auto& projection) {
        return usedProjections.contains(projection.id) && !retainedProjections.contains(projection.id);
    });
    std::unordered_set<Id> retainedVertices;
    for (const auto& edge : original.edges) {
        retainedVertices.insert(edge.a);
        retainedVertices.insert(edge.b);
    }
    for (const auto& projection : original.projections) {
        retainedVertices.insert(projection.vertices.begin(), projection.vertices.end());
    }
    std::erase_if(original.vertices, [&](const auto& vertex) {
        return usedVertices.contains(vertex.id) && !retainedVertices.contains(vertex.id);
    });
    pruneComponents(draft, original);
    auto& moved = draft.selections.at(command.selection);
    moved.mesh = separated.id;
    moved.ids = movedFaces;
    document.nodes.push_back({.id = document.allocateId(), .name = separated.name, .parent = node.parent,
        .transform = node.transform, .mesh = separated.id});
    document.meshes.push_back(std::move(separated));
}

}
