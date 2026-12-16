#include "ModelEditing.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <set>
#include <type_traits>

#include "ModelPrimitives.h"
#include "ModelBoolean.h"
#include "ModelDeformation.h"
#include "ModelMeshEditing.h"
#include "ModelTopology.h"
#include "ModelUv.h"
#include "model/ModelTransforms.h"
#include "model/TriangulateFace.h"
#include "session/Validation.h"

namespace eld::forge {
using namespace model_command;
namespace {

namespace doc = graphics::model_document;
using Id = graphics::ModelElementId;

[[noreturn]] void invalid(const std::string& message) { throw ForgeError(ErrorKind::Operation, message); }

const ModelCommandResult& result(const ModelResults& names, const std::string& name) {
    const auto it = names.find(name);
    if (it == names.end()) {
        throw ForgeError(ErrorKind::Selection, "Unknown model result " + name);
    }
    return it->second;
}

Id meshId(const ModelResults& names, const std::string& name) {
    const auto& target = result(names, name);
    if (target.mesh) {
        return *target.mesh;
    }
    if (target.selection) {
        return target.selection->mesh;
    }
    throw ForgeError(ErrorKind::Selection, "Result does not identify a mesh: " + name);
}

const ModelSelection& selection(const ModelResults& names, const std::string& name) {
    const auto& target = result(names, name);
    if (!target.selection || target.selection->ids.empty()) {
        throw ForgeError(ErrorKind::Selection, "Expected a nonempty selection: " + name);
    }
    return *target.selection;
}

std::set<Id> selectedVertices(const doc::Mesh& mesh, const ModelSelection& selection) {
    std::set<Id> result;
    for (const auto id : selection.ids) {
        switch (selection.element) {
            case ModelElement::Vertex:
                mesh.vertices.at(id);
                result.insert(id);
                break;
            case ModelElement::Edge: {
                const auto& edge = mesh.edges.at(id);
                result.insert(edge.a);
                result.insert(edge.b);
                break;
            }
            case ModelElement::Face:
                for (const auto& corner : mesh.faces.at(id).corners) {
                    result.insert(corner.vertex);
                }
                break;
        }
    }
    return result;
}

std::vector<Id> selectByBounds(const doc::Mesh& mesh, const SelectByBounds& request) {
    const auto a = request.minimum;
    const auto b = request.maximum;
    if (!(a.x <= b.x && a.y <= b.y && a.z <= b.z)) {
        invalid("Bounds minimum must precede maximum");
    }
    const auto inside = [&](Id id) {
        const auto p = mesh.vertices.at(id).position;
        return a.x <= p.x && p.x <= b.x && a.y <= p.y && p.y <= b.y && a.z <= p.z && p.z <= b.z;
    };
    std::vector<Id> result;
    switch (request.element) {
        case ModelElement::Vertex:
            for (const auto& [id, vertex] : mesh.vertices) {
                if (inside(id)) {
                    result.push_back(id);
                }
            }
            break;
        case ModelElement::Edge:
            for (const auto& [id, edge] : mesh.edges) {
                if (inside(edge.a) && inside(edge.b)) {
                    result.push_back(id);
                }
            }
            break;
        case ModelElement::Face:
            for (const auto& [id, face] : mesh.faces) {
                if (std::ranges::all_of(face.corners, [&](const auto& corner) { return inside(corner.vertex); })) {
                    result.push_back(id);
                }
            }
            break;
    }
    return result;
}

ModelSelection connected(const doc::Mesh& mesh, const ModelSelection& selection) {
    const auto seeds = selectedVertices(mesh, selection);
    std::set<Id> joined;
    for (const auto& component : mesh.connectedComponents()) {
        if (std::ranges::any_of(component, [&](auto id) { return seeds.contains(id); })) {
            joined.insert(component.begin(), component.end());
        }
    }
    ModelSelection result{selection.mesh, selection.element, {}};
    if (selection.element == ModelElement::Vertex) {
        result.ids.assign(joined.begin(), joined.end());
    } else if (selection.element == ModelElement::Edge) {
        for (const auto& [id, edge] : mesh.edges) {
            if (joined.contains(edge.a)) {
                result.ids.push_back(id);
            }
        }
    } else {
        for (const auto& [id, face] : mesh.faces) {
            if (joined.contains(face.corners.front().vertex)) {
                result.ids.push_back(id);
            }
        }
    }
    return result;
}

void rejectSkin(const graphics::ModelDocument& document, Id mesh) {
    if (std::ranges::any_of(document.skins, [&](const auto& entry) { return entry.second.mesh == mesh; })) {
        invalid("Editing a weighted mesh requires transferring its skin binding");
    }
}

void requireFaces(const ModelSelection& selected) {
    if (selected.element != ModelElement::Face) {
        invalid("The operation requires a face selection");
    }
}

ModelSelection extrude(graphics::ModelDocument& document, const ModelSelection& selection, math::Vec3 displacement) {
    requireFaces(selection);
    rejectSkin(document, selection.mesh);
    if (!std::isfinite(displacement.length()) || displacement.length() == 0) {
        invalid("Extrusion displacement must be finite and nonzero");
    }
    auto& mesh = document.meshes.at(selection.mesh);
    const auto vertices = selectedVertices(mesh, selection);
    struct Boundary { Id a, b; std::optional<Id> material; std::optional<std::uint16_t> group; };
    std::map<Id, Boundary> boundary;
    std::set<Id> interior;
    for (const auto id : selection.ids) {
        const auto& face = mesh.faces.at(id);
        graphics::triangulateFace(mesh, face);
        if (face.projection || (face.material && document.materials.at(*face.material).baseColorTexture) ||
            std::ranges::any_of(face.corners, [](const auto& corner) { return corner.normal || corner.color; })) {
            invalid("Extrusion needs untextured faces without authored corner colors or normals");
        }
        for (std::size_t i = 0; i < face.corners.size(); ++i) {
            const auto& a = face.corners[i];
            const auto& b = face.corners[(i + 1) % face.corners.size()];
            if (mesh.facesUsing(a.edge).size() > 2 || interior.contains(a.edge)) {
                invalid("Extrusion requires manifold adjacency");
            }
            if (const auto old = boundary.find(a.edge); old == boundary.end()) {
                boundary.emplace(a.edge, Boundary{a.vertex, b.vertex, face.material, face.deformationGroup});
            } else {
                if (old->second.a != b.vertex || old->second.b != a.vertex) {
                    invalid("Selected faces disagree on shared edge winding");
                }
                boundary.erase(old);
                interior.insert(a.edge);
            }
        }
    }
    if (boundary.empty()) {
        invalid("Extrusion region has no boundary");
    }
    std::map<Id, unsigned> in, out;
    for (const auto& [id, edge] : boundary) {
        ++out[edge.a];
        ++in[edge.b];
        if ((mesh.vertices.at(edge.b).position - mesh.vertices.at(edge.a).position).cross(displacement).length() == 0) {
            invalid("Extrusion collapses a boundary wall");
        }
    }
    for (const auto& [id, count] : out) {
        if (count != 1 || in[id] != 1) {
            invalid("Extrusion boundary must form disjoint closed loops");
        }
    }

    std::map<Id, Id> lifted;
    for (const auto id : vertices) {
        const auto created = document.allocateId();
        auto vertex = mesh.vertices.at(id);
        vertex.position = vertex.position + displacement;
        mesh.vertices.emplace(created, vertex);
        lifted.emplace(id, created);
    }
    for (const auto id : selection.ids) {
        auto& face = mesh.faces.at(id);
        for (auto& corner : face.corners) {
            corner.vertex = lifted.at(corner.vertex);
        }
    }
    for (const auto& [id, edge] : boundary) {
        const auto wall = document.addFace(mesh, std::array{edge.a, edge.b, lifted.at(edge.b), lifted.at(edge.a)});
        auto& face = mesh.faces.at(wall);
        face.material = edge.material;
        face.deformationGroup = edge.group;
        face.shading = doc::Shading::Flat;
    }
    document.rebuildEdges(mesh);
    std::set<Id> used;
    for (const auto& [id, edge] : mesh.edges) {
        used.insert(edge.a);
        used.insert(edge.b);
    }
    for (const auto& [id, projection] : mesh.projections) {
        used.insert(projection.basis.begin(), projection.basis.end());
    }
    for (const auto id : vertices) {
        if (!used.contains(id)) {
            mesh.vertices.erase(id);
        }
    }
    return selection;
}

ModelSelection triangulate(graphics::ModelDocument& document, const ModelSelection& selected) {
    requireFaces(selected);
    auto& mesh = document.meshes.at(selected.mesh);
    ModelSelection result{selected.mesh, ModelElement::Face, {}};
    for (auto id : selected.ids) {
        const auto face = mesh.faces.at(id);
        const auto triangles = graphics::triangulateFace(mesh, face);
        std::set<Id> retained;
        for (const auto& triangle : triangles) {
            const auto triangleId = retained.empty() ? id : document.allocateId();
            auto part = face;
            part.corners.clear();
            for (const auto index : triangle) {
                auto corner = face.corners[index];
                if (!retained.insert(corner.id).second) {
                    corner.id = document.allocateId();
                }
                part.corners.push_back(corner);
            }
            mesh.faces.insert_or_assign(triangleId, std::move(part));
            result.ids.push_back(triangleId);
        }
    }
    document.rebuildEdges(mesh);
    return result;
}

ModelCommandResult duplicate(graphics::ModelDocument& document, Id meshId) {
    rejectSkin(document, meshId);
    const auto& source = document.meshes.at(meshId);
    const auto newId = document.allocateId();
    const auto nodeId = document.allocateId();
    auto& mesh = document.meshes[newId];
    mesh.name = source.name;
    std::map<Id, Id> vertices, edges, projections;
    for (const auto& [id, vertex] : source.vertices) {
        const auto target = document.allocateId();
        vertices.emplace(id, target);
        mesh.vertices.emplace(target, vertex);
    }
    for (const auto& [id, edge] : source.edges) {
        const auto target = document.allocateId();
        edges.emplace(id, target);
        mesh.edges.emplace(target, doc::Edge{vertices.at(edge.a), vertices.at(edge.b), edge.sharp, edge.seam});
    }
    for (const auto& [id, projection] : source.projections) {
        const auto target = document.allocateId();
        projections.emplace(id, target);
        const auto [a, b, c] = projection.basis;
        mesh.projections.emplace(target, doc::TextureProjection{{vertices.at(a), vertices.at(b), vertices.at(c)}});
    }
    for (const auto& [id, face] : source.faces) {
        auto copy = face;
        if (copy.projection) {
            copy.projection = projections.at(*copy.projection);
        }
        for (auto& corner : copy.corners) {
            corner.id = document.allocateId();
            corner.vertex = vertices.at(corner.vertex);
            corner.edge = edges.at(corner.edge);
        }
        mesh.faces.emplace(document.allocateId(), std::move(copy));
    }
    document.nodes.emplace(nodeId, doc::Node{.mesh = newId});
    return {.mesh = newId, .node = nodeId};
}

math::Mat4 rotate(math::Vec3 axis, float angle) {
    const float length = axis.length();
    if (!std::isfinite(length) || length <= 0 || !std::isfinite(angle)) {
        invalid("Rotation requires a finite angle and nonzero axis");
    }
    const auto u = axis * (1 / length);
    const float c = std::cos(angle), s = std::sin(angle), k = 1 - c;
    math::Mat4 rotation = math::Mat4::identity();
    const std::array components{u.x, u.y, u.z};
    rotation.m[1][0] = -u.z * s;
    rotation.m[2][0] = u.y * s;
    rotation.m[0][1] = u.z * s;
    rotation.m[2][1] = -u.x * s;
    rotation.m[0][2] = -u.y * s;
    rotation.m[1][2] = u.x * s;
    for (unsigned column = 0; column < 3; ++column) {
        for (unsigned row = 0; row < 3; ++row) {
            rotation.m[column][row] += components[column] * components[row] * k + (column == row ? c : 0);
        }
    }
    return rotation;
}

math::Mat4 around(const math::Mat4& matrix, math::Vec3 pivot) {
    return math::Mat4::translation(pivot * -1) * matrix * math::Mat4::translation(pivot);
}

void transform(graphics::ModelDocument& document, const ModelCommandResult& object, const math::Mat4& matrix) {
    if (object.node && !object.selection) {
        auto& node = document.nodes.at(*object.node);
        node.local = node.local * matrix;
        return;
    }
    const auto& selected = *object.selection;
    rejectSkin(document, selected.mesh);
    auto& mesh = document.meshes.at(selected.mesh);
    const auto vertices = selectedVertices(mesh, selected);
    const bool all = vertices.size() == mesh.vertices.size();
    const double det = graphics::determinant(matrix);
    if (det == 0 || (det < 0 && !all)) {
        invalid("A geometry reflection requires an entire mesh and a nonsingular transform");
    }
    for (auto id : vertices) {
        auto& position = mesh.vertices.at(id).position;
        const auto point = matrix.transform({position.x, position.y, position.z, 1});
        position = {point.x, point.y, point.z};
    }
    for (auto& [id, face] : mesh.faces) {
        if (std::ranges::any_of(face.corners, [&](const auto& corner) { return vertices.contains(corner.vertex); })) {
            if (std::ranges::any_of(face.corners, [](const auto& corner) { return corner.normal.has_value(); })) {
                invalid("Geometry transforms of authored normals require an explicit normal transfer");
            }
            if (det < 0) {
                std::reverse(face.corners.begin() + 1, face.corners.end());
            }
            graphics::triangulateFace(mesh, face);
        }
    }
    if (det < 0) {
        document.rebuildEdges(mesh);
    }
}

const ModelCommandResult& transformTarget(const ModelResults& results, const std::string& name) {
    const auto& target = result(results, name);
    if (!target.node && (!target.selection || target.selection->ids.empty())) {
        invalid("Transform requires a node or nonempty geometry selection");
    }
    return target;
}

}

ModelCommandResult applyModelAction(graphics::ModelDocument& document, const ModelAction& action,
                                    const ModelResults& results) {
    return std::visit([&](const auto& op) -> ModelCommandResult {
        using T = std::decay_t<decltype(op)>;
        if constexpr (std::is_same_v<T, CreatePrimitive>) {
            return createPrimitive(document, op);
        } else if constexpr (std::is_same_v<T, SelectElements> || std::is_same_v<T, SelectByBounds>) {
            const auto id = meshId(results, op.mesh);
            const auto& mesh = document.meshes.at(id);
            ModelSelection selected{id, op.element, {}};
            if constexpr (std::is_same_v<T, SelectElements>) {
                selected.ids = op.ids;
                std::ranges::sort(selected.ids);
                selected.ids.erase(std::unique(selected.ids.begin(), selected.ids.end()), selected.ids.end());
                selectedVertices(mesh, selected);
            } else {
                selected.ids = selectByBounds(mesh, op);
            }
            return {.selection = std::move(selected)};
        } else if constexpr (std::is_same_v<T, SelectByMaterial>) {
            const auto id = meshId(results, op.mesh);
            const auto material = result(results, op.material).material;
            if (!material || !document.materials.contains(*material)) {
                invalid("Result does not identify a material");
            }
            ModelSelection selected{id, ModelElement::Face, {}};
            for (const auto& [face, data] : document.meshes.at(id).faces) {
                if (data.material == material) {
                    selected.ids.push_back(face);
                }
            }
            return {.selection = std::move(selected)};
        } else if constexpr (std::is_same_v<T, SelectConnected>) {
            const auto& selected = selection(results, op.selection);
            return {.selection = connected(document.meshes.at(selected.mesh), selected)};
        } else if constexpr (std::is_same_v<T, Collapse>) {
            return {.selection = collapseEdges(document, selection(results, op.selection))};
        } else if constexpr (std::is_same_v<T, Weld>) {
            return {.selection = weldVertices(document, selection(results, op.selection), op.distance)};
        } else if constexpr (std::is_same_v<T, Dissolve>) {
            return {.selection = dissolveEdges(document, selection(results, op.selection))};
        } else if constexpr (std::is_same_v<T, Split>) {
            return {.selection = splitFaces(document, selection(results, op.selection))};
        } else if constexpr (std::is_same_v<T, Decimate>) {
            return {.selection = decimatePlanarFans(document, selection(results, op.selection))};
        } else if constexpr (std::is_same_v<T, Bridge>) {
            return {.selection = bridgeBoundaries(document, selection(results, op.first), selection(results, op.second), op.offset)};
        } else if constexpr (std::is_same_v<T, LoopCut>) {
            return {.selection = cutQuadStrip(document, selection(results, op.selection))};
        } else if constexpr (std::is_same_v<T, Inset>) {
            return {.selection = insetFaces(document, selection(results, op.selection), op.width)};
        } else if constexpr (std::is_same_v<T, Subdivide>) {
            return {.selection = subdivideEdges(document, selection(results, op.selection))};
        } else if constexpr (std::is_same_v<T, Bevel>) {
            return {.selection = bevelVertices(document, selection(results, op.selection), op.width)};
        } else if constexpr (std::is_same_v<T, model_command::Fill>) {
            return {.selection = fillBoundary(document, selection(results, op.selection))};
        } else if constexpr (std::is_same_v<T, Extrude>) {
            return {.selection = extrude(document, selection(results, op.selection), op.displacement)};
        } else if constexpr (std::is_same_v<T, Triangulate>) {
            return {.selection = triangulate(document, selection(results, op.selection))};
        } else if constexpr (std::is_same_v<T, DeleteFaces>) {
            const auto& selected = selection(results, op.selection);
            requireFaces(selected);
            auto& mesh = document.meshes.at(selected.mesh);
            for (const auto id : selected.ids) {
                if (mesh.faces.erase(id) != 1) {
                    invalid("Face selection has expired");
                }
            }
            document.rebuildEdges(mesh);
            return {.mesh = selected.mesh};
        } else if constexpr (std::is_same_v<T, MergeMeshes>) {
            std::vector<ModelCommandResult> targets;
            for (const auto& name : op.targets) {
                targets.push_back(result(results, name));
            }
            return mergeModelMeshes(document, targets);
        } else if constexpr (std::is_same_v<T, SeparateMesh>) {
            return separateModelMesh(document, meshId(results, op.mesh));
        } else if constexpr (std::is_same_v<T, RecalculateNormals> || std::is_same_v<T, FlipNormals>) {
            const auto& selected = selection(results, op.selection);
            requireFaces(selected);
            auto& mesh = document.meshes.at(selected.mesh);
            for (const auto id : selected.ids) {
                auto& face = mesh.faces.at(id);
                if constexpr (std::is_same_v<T, FlipNormals>) {
                    std::reverse(face.corners.begin() + 1, face.corners.end());
                    for (auto& corner : face.corners) {
                        if (corner.normal) corner.normal = *corner.normal * -1.0f;
                    }
                } else {
                    graphics::triangulateFace(mesh, face);
                    face.shading = op.smooth ? doc::Shading::Smooth : doc::Shading::Flat;
                    for (auto& corner : face.corners) corner.normal.reset();
                }
            }
            if constexpr (std::is_same_v<T, FlipNormals>) document.rebuildEdges(mesh);
            return {.selection = selected};
        } else if constexpr (std::is_same_v<T, DuplicateMesh>) {
            return duplicate(document, meshId(results, op.mesh));
        } else if constexpr (std::is_same_v<T, CreateMaterial>) {
            const auto material = document.allocateId();
            document.materials.emplace(material, doc::Material{.color = op.color, .opacity = op.opacity,
                .alphaMode = op.opacity == 1 ? doc::AlphaMode::Opaque : doc::AlphaMode::Blend});
            return {.material = material};
        } else if constexpr (std::is_same_v<T, AssignMaterial>) {
            const auto& selected = selection(results, op.selection);
            requireFaces(selected);
            const auto material = result(results, op.material).material;
            if (!material || !document.materials.contains(*material)) {
                invalid("Result does not identify a material");
            }
            for (auto face : selected.ids) {
                document.meshes.at(selected.mesh).faces.at(face).material = *material;
            }
            return {.material = material, .selection = selected};
        } else if constexpr (std::is_same_v<T, Recolor> || std::is_same_v<T, Retexture>) {
            const auto& selected = selection(results, op.selection);
            requireFaces(selected);
            std::map<std::optional<Id>, Id> modified;
            std::optional<Id> texture;
            if constexpr (std::is_same_v<T, Retexture>) {
                texture = document.allocateId();
                document.textures.emplace(*texture, doc::Texture{.source = op.texture});
            }
            for (const auto id : selected.ids) {
                auto& face = document.meshes.at(selected.mesh).faces.at(id);
                const auto [replacement, created] = modified.try_emplace(face.material, 0);
                if (created) {
                    auto material = face.material ? document.materials.at(*face.material) : doc::Material{};
                    if constexpr (std::is_same_v<T, Recolor>) {
                        material.color = op.color;
                        material.hsl.reset();
                    } else {
                        material.baseColorTexture = texture;
                    }
                    replacement->second = document.allocateId();
                    document.materials.emplace(replacement->second, std::move(material));
                }
                face.material = replacement->second;
                if constexpr (std::is_same_v<T, Retexture>) {
                    face.projection.reset();
                }
            }
            return {.selection = selected};
        } else if constexpr (std::is_same_v<T, BooleanSolid>) {
            const auto& first = result(results, op.first);
            const auto& second = result(results, op.second);
            if (!first.node || !second.node) invalid("Boolean requires two named nodes");
            return combineBoxSolids(document, *first.node, *second.node, op.operation);
        } else if constexpr (std::is_same_v<T, Bend> || std::is_same_v<T, Twist> ||
                             std::is_same_v<T, Taper> || std::is_same_v<T, Inflate> || std::is_same_v<T, Smooth>) {
            const auto& selected = selection(results, op.selection);
            rejectSkin(document, selected.mesh);
            auto& mesh = document.meshes.at(selected.mesh);
            const auto vertices = selectedVertices(mesh, selected);
            DeformSelection deformation(mesh, vertices);
            if constexpr (std::is_same_v<T, Bend>) deformation.bend(op.axis, op.pivot, op.curvature);
            if constexpr (std::is_same_v<T, Twist>) deformation.twist(op.axis, op.pivot, op.radiansPerUnit);
            if constexpr (std::is_same_v<T, Taper>) deformation.taper(op.axis, op.pivot, op.rate);
            if constexpr (std::is_same_v<T, Inflate>) deformation.inflate(op.distance);
            if constexpr (std::is_same_v<T, Smooth>) deformation.smooth(op.amount, op.iterations);
            return {.selection = selected};
        } else if constexpr (std::is_same_v<T, ProjectUv> || std::is_same_v<T, UnwrapUv>) {
            const auto& selected = selection(results, op.selection);
            if constexpr (std::is_same_v<T, ProjectUv>) {
                projectUv(document, selected, op);
            } else {
                unwrapUv(document, selected);
            }
            return {.selection = selected};
        } else if constexpr (std::is_same_v<T, TranslateUv> || std::is_same_v<T, RotateUv> || std::is_same_v<T, ScaleUv>) {
            const auto& selected = selection(results, op.selection);
            requireFaces(selected);
            for (const auto id : selected.ids) {
                auto& face = document.meshes.at(selected.mesh).faces.at(id);
                face.projection.reset();
                for (auto& corner : face.corners) {
                    if (!corner.uv) {
                        invalid("UV transformation requires UVs on all selected corners");
                    }
                    auto& uv = *corner.uv;
                    if constexpr (std::is_same_v<T, TranslateUv>) {
                        uv = {uv.x + op.offset.x, uv.y + op.offset.y};
                    } else {
                        const float x = uv.x - op.pivot.x, y = uv.y - op.pivot.y;
                        if constexpr (std::is_same_v<T, RotateUv>) {
                            const float c = std::cos(op.radians), s = std::sin(op.radians);
                            uv = {op.pivot.x + c * x - s * y, op.pivot.y + s * x + c * y};
                        } else {
                            if (op.factors.x == 0 || op.factors.y == 0) invalid("UV scale must be nonsingular");
                            uv = {op.pivot.x + x * op.factors.x, op.pivot.y + y * op.factors.y};
                        }
                    }
                }
            }
            return {.selection = selected};
        } else {
            const auto& target = transformTarget(results, op.target);
            auto matrix = math::Mat4::identity();
            if constexpr (std::is_same_v<T, Translate>) {
                matrix = math::Mat4::translation(op.displacement);
            } else if constexpr (std::is_same_v<T, Rotate>) {
                matrix = around(rotate(op.axis, op.radians), op.pivot);
            } else if constexpr (std::is_same_v<T, Scale>) {
                if (op.factors.x == 0 || op.factors.y == 0 || op.factors.z == 0) {
                    invalid("Scale must be nonsingular");
                }
                matrix = around(math::Mat4::scale(op.factors), op.pivot);
            } else if constexpr (std::is_same_v<T, Mirror>) {
                const auto length = op.normal.length();
                if (!std::isfinite(length) || length <= 0) {
                    invalid("Mirror requires a finite nonzero plane normal");
                }
                const auto u = op.normal * (1 / length);
                const std::array n{u.x, u.y, u.z};
                for (unsigned column = 0; column < 3; ++column) {
                    for (unsigned row = 0; row < 3; ++row) {
                        matrix.m[column][row] -= 2 * n[column] * n[row];
                    }
                }
                matrix = around(matrix, op.point);
            } else if constexpr (std::is_same_v<T, Align>) {
                if (op.axis > 2 || !std::isfinite(op.position)) {
                    invalid("Alignment requires axis 0, 1 or 2 and a finite position");
                }
                float minimum = 0;
                if (target.selection) {
                    const auto& mesh = document.meshes.at(target.selection->mesh);
                    minimum = std::numeric_limits<float>::infinity();
                    for (const auto id : selectedVertices(mesh, *target.selection)) {
                        const auto p = mesh.vertices.at(id).position;
                        minimum = std::min(minimum, std::array{p.x, p.y, p.z}[op.axis]);
                    }
                } else {
                    minimum = document.nodes.at(*target.node).local.m[3][op.axis];
                }
                matrix.m[3][op.axis] = op.position - minimum;
            }
            transform(document, target, matrix);
            return target;
        }
    }, action);
}

}
