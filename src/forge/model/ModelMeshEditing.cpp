#include "ModelMeshEditing.h"

#include <algorithm>
#include <set>

#include "model/ModelTransforms.h"
#include "session/Validation.h"

namespace eld::forge {
namespace {

namespace doc = graphics::model_document;
using Id = graphics::ModelElementId;

[[noreturn]] void invalid(const char* message) { throw ForgeError(ErrorKind::Operation, message); }

void rejectSkin(const graphics::ModelDocument& document, Id mesh) {
    if (std::ranges::any_of(document.skins, [&](const auto& item) { return item.second.mesh == mesh; })) {
        invalid("Mesh operation would require remapping a weighted skin");
    }
}

void appendWorldMesh(graphics::ModelDocument& document, doc::Mesh& destination, const doc::Mesh& source,
                     const math::Mat4& transform) {
    const auto determinant = graphics::determinant(transform);
    if (determinant == 0) invalid("Mesh transform must be nonsingular");
    const bool reflected = determinant < 0;
    std::map<Id, Id> vertices;
    std::map<Id, Id> projections;
    for (const auto& [id, vertex] : source.vertices) {
        const auto created = document.allocateId();
        const auto [x, y, z] = graphics::transformed(transform, vertex.position);
        destination.vertices.emplace(created, doc::Vertex{{static_cast<float>(x), static_cast<float>(y),
            static_cast<float>(z)}, vertex.deformationGroup});
        vertices.emplace(id, created);
    }
    // Preserve edge flags. The ordered loops are reconnected in one pass after all instances are added.
    for (const auto& [id, edge] : source.edges) {
        destination.edges.emplace(document.allocateId(), doc::Edge{vertices.at(edge.a), vertices.at(edge.b), edge.sharp, edge.seam});
    }
    for (const auto& [id, basis] : source.projections) {
        const auto created = document.allocateId();
        const auto [a,b,c] = basis.basis;
        destination.projections.emplace(created, doc::TextureProjection{{vertices.at(a), vertices.at(b), vertices.at(c)}});
        projections.emplace(id, created);
    }
    for (const auto& [id, face] : source.faces) {
        auto copy = face;
        if (copy.projection) copy.projection = projections.at(*copy.projection);
        for (auto& corner : copy.corners) {
            corner.id = document.allocateId();
            corner.vertex = vertices.at(corner.vertex);
            if (corner.normal) {
                corner.normal = graphics::transformedNormal(transform, *corner.normal);
            }
        }
        if (reflected) std::reverse(copy.corners.begin() + 1, copy.corners.end());
        destination.faces.emplace(document.allocateId(), std::move(copy));
    }
}

}

ModelCommandResult mergeModelMeshes(graphics::ModelDocument& document, const std::vector<ModelCommandResult>& targets) {
    if (targets.size() < 2 || targets.size() > 1024) {
        invalid("Merge requires 2 to 1024 distinct mesh instances");
    }
    const auto transforms = document.worldTransforms();
    std::set<Id> movedNodes, sourceMeshes, loose;
    const auto meshId = document.allocateId();
    auto& merged = document.meshes[meshId];
    for (const auto& target : targets) {
        auto transform = math::Mat4::identity();
        auto mesh = target.mesh;
        if (target.node) {
            const auto& node = document.nodes.at(*target.node);
            if (!movedNodes.insert(*target.node).second) invalid("Merge repeats a node");
            mesh = node.mesh;
            transform = transforms.at(*target.node);
        } else if (mesh) {
            const bool instanced = std::ranges::any_of(document.nodes, [&](const auto& entry) {
                return entry.second.mesh == mesh;
            });
            if (instanced || !loose.insert(*mesh).second) invalid("Merge requires a node when a mesh is instanced");
        }
        if (!mesh || *mesh == meshId) invalid("Merge target has no mesh");
        rejectSkin(document, *mesh);
        sourceMeshes.insert(*mesh);
        appendWorldMesh(document, merged, document.meshes.at(*mesh), transform);
    }
    for (const auto id : movedNodes) {
        document.nodes.at(id).mesh.reset();
    }
    for (const auto id : sourceMeshes) {
        if (std::ranges::none_of(document.nodes, [&](const auto& entry) { return entry.second.mesh == id; })) {
            document.meshes.erase(id);
        }
    }
    document.rebuildEdges(merged);
    const auto nodeId = document.allocateId();
    document.nodes.emplace(nodeId, doc::Node{.mesh = meshId});
    return {.mesh = meshId, .node = nodeId, .createdMeshes = {meshId}, .createdNodes = {nodeId}};
}

ModelCommandResult separateModelMesh(graphics::ModelDocument& document, Id meshId) {
    rejectSkin(document, meshId);
    auto& source = document.meshes.at(meshId);
    const auto components = source.connectedComponents();
    if (components.size() < 2) invalid("Separate requires disconnected mesh components");

    std::map<Id, std::size_t> componentOf;
    for (std::size_t i = 0; i < components.size(); ++i) {
        for (const auto vertex : components[i]) componentOf.emplace(vertex, i);
    }
    std::map<Id, std::size_t> projectionComponents;
    for (const auto& [id, projection] : source.projections) {
        const auto [a, b, c] = projection.basis;
        const auto component = componentOf.at(a);
        if (componentOf.at(b) != component || componentOf.at(c) != component) {
            invalid("Cannot separate a texture projection spanning components");
        }
        projectionComponents.emplace(id, component);
    }
    for (const auto& [id, face] : source.faces) {
        if (face.projection && projectionComponents.at(*face.projection) != componentOf.at(face.corners.front().vertex)) {
            invalid("Cannot separate a face from its texture projection");
        }
    }
    std::vector<Id> sourceNodes;
    for (const auto& [id, node] : document.nodes) {
        if (node.mesh == meshId) sourceNodes.push_back(id);
    }
    ModelCommandResult result{.mesh = meshId};
    std::vector<doc::Mesh*> destination{&source};
    for (std::size_t i = 1; i < components.size(); ++i) {
        const auto newId = document.allocateId();
        result.createdMeshes.push_back(newId);
        auto& mesh = document.meshes[newId];
        mesh.name = source.name;
        destination.push_back(&mesh);
        for (const auto id : sourceNodes) {
            auto node = document.nodes.at(id);
            node.mesh = newId;
            const auto newNode = document.allocateId();
            document.nodes.emplace(newNode, std::move(node));
            result.createdNodes.push_back(newNode);
        }
        for (const auto vertex : components[i]) mesh.vertices.insert(source.vertices.extract(vertex));
    }
    for (auto it = source.edges.begin(); it != source.edges.end();) {
        const auto component = componentOf.at(it->second.a);
        const auto current = it++;
        if (component) destination[component]->edges.insert(source.edges.extract(current));
    }
    for (auto it = source.faces.begin(); it != source.faces.end();) {
        const auto component = componentOf.at(it->second.corners.front().vertex);
        const auto current = it++;
        if (component) destination[component]->faces.insert(source.faces.extract(current));
    }
    for (const auto& [id, component] : projectionComponents) {
        if (component) destination[component]->projections.insert(source.projections.extract(id));
    }
    return result;
}

}
