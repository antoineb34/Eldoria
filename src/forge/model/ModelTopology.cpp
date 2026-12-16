#include "ModelTopology.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "model/TriangulateFace.h"
#include "session/Validation.h"

namespace eld::forge {
namespace {

namespace doc = graphics::model_document;
using Id = graphics::ModelElementId;

[[noreturn]] void invalid(const char* message) { throw ForgeError(ErrorKind::Operation, message); }

void rejectRig(const graphics::ModelDocument& document, Id mesh) {
    if (std::ranges::any_of(document.skins, [&](const auto& entry) { return entry.second.mesh == mesh; })) {
        invalid("Topology operation requires a mesh without weighted skinning");
    }
}

bool authored(const doc::Corner& corner) { return corner.color || corner.normal || corner.uv; }

std::vector<Id> orientedLoop(const std::map<Id, Id>& successor) {
    if (successor.size() < 3) {
        invalid("Boundary needs at least three distinct vertices");
    }
    const auto first = successor.begin()->first;
    std::vector<Id> loop;
    auto current = first;
    do {
        if (!successor.contains(current) || loop.size() == successor.size()) {
            invalid("Boundary must form one simple directed loop");
        }
        loop.push_back(current);
        current = successor.at(current);
    } while (current != first);
    if (loop.size() != successor.size()) {
        invalid("Boundary selection contains more than one loop");
    }
    return loop;
}

const doc::Corner& nextCorner(const doc::Face& face, std::size_t index) {
    return face.corners[(index + 1) % face.corners.size()];
}

std::size_t indexAt(const doc::Face& face, Id vertex) {
    const auto found = std::ranges::find(face.corners, vertex, &doc::Corner::vertex);
    return static_cast<std::size_t>(found - face.corners.begin());
}

}

namespace {

std::vector<Id> boundaryLoop(const doc::Mesh& mesh, const ModelSelection& selected) {
    if (selected.element != ModelElement::Edge) invalid("Boundary operations require selected edges");
    std::map<Id, Id> successor;
    for (const auto id : selected.ids) {
        const auto adjacent = mesh.facesUsing(id);
        if (adjacent.size() != 1) invalid("Each selected edge must bound exactly one face");
        const auto& face = mesh.faces.at(adjacent.front());
        const auto first = std::ranges::find(face.corners, id, &doc::Corner::edge);
        const auto& second = nextCorner(face, static_cast<std::size_t>(first - face.corners.begin()));
        if (!successor.emplace(second.vertex, first->vertex).second) {
            invalid("Edges must form one consistently oriented boundary");
        }
    }
    return orientedLoop(successor);
}

}

ModelSelection fillBoundary(graphics::ModelDocument& document, const ModelSelection& selected) {
    auto& mesh = document.meshes.at(selected.mesh);
    const auto loop = boundaryLoop(mesh, selected);
    const auto face = document.addFace(mesh, loop);
    mesh.faces.at(face).shading = doc::Shading::Flat;
    graphics::triangulateFace(mesh, mesh.faces.at(face));
    document.rebuildEdges(mesh);
    return {selected.mesh, ModelElement::Face, {face}};
}

ModelSelection bevelVertices(graphics::ModelDocument& document, const ModelSelection& selected, float width) {
    if (selected.element != ModelElement::Vertex || !std::isfinite(width) || width <= 0) {
        invalid("Bevel requires a vertex selection and a finite positive width");
    }
    rejectRig(document, selected.mesh);
    auto& mesh = document.meshes.at(selected.mesh);
    ModelSelection result{selected.mesh, ModelElement::Face, {}};
    std::set<Id> usedFaces;
    const auto components = mesh.connectedComponents();
    for (const auto vertex : selected.ids) {
        const auto edges = mesh.edgesAt(vertex);
        const auto faces = mesh.facesAt(vertex);
        const auto source = mesh.vertices.at(vertex);
        if (edges.size() != 3 || faces.size() != 3 || source.deformationGroup) {
            invalid("Vertex bevel requires an unbound three-edge manifold corner");
        }
        if (std::ranges::any_of(mesh.projections, [&](const auto& entry) {
            return std::ranges::find(entry.second.basis, vertex) != entry.second.basis.end();
        })) {
            invalid("Vertex bevel would replace a texture projection basis");
        }

        std::map<Id, Id> cuts;
        for (const auto edgeId : edges) {
            const auto& edge = mesh.edges.at(edgeId);
            if (mesh.facesUsing(edgeId).size() != 2 || edge.sharp || edge.seam) {
                invalid("Vertex bevel requires closed adjacency without explicit seams or sharp flags");
            }
            const auto other = edge.a == vertex ? edge.b : edge.a;
            const auto delta = mesh.vertices.at(other).position - source.position;
            const auto length = delta.length();
            if (!(width < length)) {
                invalid("Bevel width reaches an adjacent vertex");
            }
            const auto created = document.allocateId();
            cuts.emplace(other, created);
            mesh.vertices.emplace(created, doc::Vertex{source.position + delta * (width / length), {}});
        }

        std::map<Id, Id> successor;
        std::optional<Id> material = mesh.faces.at(faces.front()).material;
        for (const auto faceId : faces) {
            auto& face = mesh.faces.at(faceId);
            if (!usedFaces.insert(faceId).second || face.projection || face.deformationGroup ||
                (face.material && document.materials.at(*face.material).baseColorTexture) ||
                std::ranges::any_of(face.corners, authored)) {
                invalid("Vertex bevel requires disjoint untextured corners without binding or authored corner attributes");
            }
            if (face.material != material) {
                invalid("Vertex bevel requires one shared material across its incident faces");
            }
            const auto index = indexAt(face, vertex);
            const auto& prev = face.corners[(index + face.corners.size() - 1) % face.corners.size()];
            const auto& next = nextCorner(face, index);
            const auto a = cuts.at(prev.vertex);
            const auto b = cuts.at(next.vertex);
            if (!successor.emplace(b, a).second) {
                invalid("Incident faces disagree on bevel winding");
            }
            auto& corner = face.corners[index];
            corner.vertex = a;
            face.corners.insert(face.corners.begin() + index + 1, {document.allocateId(), b, 0, {}, {}, {}});
            graphics::triangulateFace(mesh, face);
        }

        const auto loop = orientedLoop(successor);
        const auto p = mesh.vertices.at(loop[0]).position;
        const auto q = mesh.vertices.at(loop[1]).position;
        const auto r = mesh.vertices.at(loop[2]).position;
        const auto normal = (q - p).cross(r - p).normalized();
        if (normal.dot(source.position - p) <= 0) {
            invalid("Vertex bevel requires a convex corner with outward winding");
        }
        const auto component = std::ranges::find_if(components, [&](const auto& group) {
            return std::ranges::binary_search(group, vertex);
        });
        for (const auto id : *component) {
            if (id != vertex && mesh.vertices.contains(id) && normal.dot(mesh.vertices.at(id).position - p) > 1e-5f) {
                invalid("Bevel plane cuts unrelated vertices in the same component");
            }
        }
        const auto cap = document.addFace(mesh, loop);
        mesh.faces.at(cap).material = material;
        mesh.faces.at(cap).shading = doc::Shading::Flat;
        mesh.vertices.erase(vertex);
        result.ids.push_back(cap);
        document.rebuildEdges(mesh);
    }
    return result;
}

ModelSelection insetFaces(graphics::ModelDocument& document, const ModelSelection& selected, float width) {
    if (selected.element != ModelElement::Face || !std::isfinite(width) || width <= 0) {
        invalid("Inset requires selected faces and a finite positive width");
    }
    rejectRig(document, selected.mesh);
    auto& mesh = document.meshes.at(selected.mesh);
    std::set<Id> selectedEdges;
    for (const auto id : selected.ids) {
        const auto& face = mesh.faces.at(id);
        for (const auto& corner : face.corners) {
            if (!selectedEdges.insert(corner.edge).second) {
                invalid("Inset operates on faces that do not share an edge");
            }
        }
    }

    for (const auto id : selected.ids) {
        auto& cap = mesh.faces.at(id);
        if (cap.projection || (cap.material && document.materials.at(*cap.material).baseColorTexture) ||
            std::ranges::any_of(cap.corners, authored)) {
            invalid("Inset requires untextured faces without authored corner attributes");
        }
        const auto triangle = graphics::triangulateFace(mesh, cap).front();
        std::vector<Id> outside, inside;
        std::vector<math::Vec3> points, normals;
        for (const auto& corner : cap.corners) {
            outside.push_back(corner.vertex);
            points.push_back(mesh.vertices.at(corner.vertex).position);
        }
        const auto size = points.size();
        const auto anchor = points[triangle[0]];
        const auto normal = (points[triangle[1]] - anchor).cross(points[triangle[2]] - anchor).normalized();
        for (std::size_t i = 0; i < size; ++i) {
            const auto next = (i + 1) % size;
            normals.push_back(normal.cross(points[next] - points[i]).normalized());
        }
        for (std::size_t i = 0; i < size; ++i) {
            const auto previous = (i + size - 1) % size;
            const auto next = (i + 1) % size;
            if ((points[i] - points[previous]).cross(points[next] - points[i]).dot(normal) <= 0) {
                invalid("Inset requires a strictly convex polygon");
            }
            const auto divisor = 1 + normals[previous].dot(normals[i]);
            if (divisor <= 1e-6f) invalid("Inset corner has no stable bisector");
            const auto point = points[i] + (normals[previous] + normals[i]) * (width / divisor);
            for (std::size_t j = 0; j < size; ++j) {
                if (normals[j].dot(point - points[j]) < width - width * 1e-5f) {
                    invalid("Inset width collapses the polygon");
                }
            }
            const auto vertex = document.allocateId();
            inside.push_back(vertex);
            mesh.vertices.emplace(vertex, doc::Vertex{point, mesh.vertices.at(outside[i]).deformationGroup});
            cap.corners[i].vertex = vertex;
        }
        graphics::triangulateFace(mesh, cap);
        for (std::size_t i = 0; i < size; ++i) {
            const auto next = (i + 1) % size;
            const auto border = document.addFace(mesh, std::array{outside[i], outside[next], inside[next], inside[i]});
            auto& face = mesh.faces.at(border);
            face.material = cap.material;
            face.shading = cap.shading;
            face.sortPriority = cap.sortPriority;
            face.deformationGroup = cap.deformationGroup;
            graphics::triangulateFace(mesh, face);
        }
    }
    document.rebuildEdges(mesh);
    return selected;
}

ModelSelection subdivideEdges(graphics::ModelDocument& document, const ModelSelection& selected) {
    if (selected.element != ModelElement::Edge) {
        invalid("Subdivide requires selected edges");
    }
    rejectRig(document, selected.mesh);
    auto& mesh = document.meshes.at(selected.mesh);
    std::map<Id, Id> points;
    struct Flags { bool sharp, seam; };
    std::map<std::pair<Id, Id>, Flags> flags;
    ModelSelection result{selected.mesh, ModelElement::Vertex, {}};
    for (const auto id : selected.ids) {
        const auto& edge = mesh.edges.at(id);
        const auto& a = mesh.vertices.at(edge.a);
        const auto& b = mesh.vertices.at(edge.b);
        if (edge.a == edge.b || (a.position - b.position).length() == 0 ||
            a.deformationGroup != b.deformationGroup || mesh.facesUsing(id).empty()) {
            invalid("Subdivide requires a noncollapsed surface edge with matched vertex groups");
        }
        const auto point = document.allocateId();
        mesh.vertices.emplace(point, doc::Vertex{a.position * 0.5f + b.position * 0.5f, a.deformationGroup});
        points.emplace(id, point);
        flags.emplace(std::minmax(edge.a, point), Flags{edge.sharp, edge.seam});
        flags.emplace(std::minmax(edge.b, point), Flags{edge.sharp, edge.seam});
        result.ids.push_back(point);
    }

    for (auto& [id, face] : mesh.faces) {
        if (std::ranges::none_of(face.corners, [&](const auto& corner) { return points.contains(corner.edge); })) {
            continue;
        }
        std::vector<doc::Corner> loop;
        for (std::size_t i = 0; i < face.corners.size(); ++i) {
            const auto& a = face.corners[i];
            const auto& b = nextCorner(face, i);
            loop.push_back(a);
            if (const auto point = points.find(a.edge); point != points.end()) {
                if (a.uv.has_value() != b.uv.has_value() || a.color.has_value() != b.color.has_value() ||
                    a.normal.has_value() != b.normal.has_value()) {
                    invalid("Cannot interpolate an edge with an attribute present at only one corner");
                }
                doc::Corner corner{document.allocateId(), point->second, 0, {}, {}, {}};
                if (a.uv) corner.uv = math::Vec2{(a.uv->x + b.uv->x) * 0.5f, (a.uv->y + b.uv->y) * 0.5f};
                if (a.normal) corner.normal = (*a.normal + *b.normal).normalized();
                if (a.color) corner.color = math::Vec4{
                    (a.color->x + b.color->x) * 0.5f, (a.color->y + b.color->y) * 0.5f,
                    (a.color->z + b.color->z) * 0.5f, (a.color->w + b.color->w) * 0.5f
                };
                loop.push_back(corner);
            }
        }
        face.corners = std::move(loop);
        graphics::triangulateFace(mesh, face);
    }
    document.rebuildEdges(mesh);
    for (auto& [id, edge] : mesh.edges) {
        if (const auto saved = flags.find(std::minmax(edge.a, edge.b)); saved != flags.end()) {
            edge.sharp = saved->second.sharp;
            edge.seam = saved->second.seam;
        }
    }
    return result;
}

ModelSelection bridgeBoundaries(graphics::ModelDocument& document, const ModelSelection& first,
                               const ModelSelection& second, std::uint16_t offset) {
    if (first.mesh != second.mesh) invalid("Bridge requires two boundary loops within one mesh");
    rejectRig(document, first.mesh);
    auto& mesh = document.meshes.at(first.mesh);
    const auto a = boundaryLoop(mesh, first);
    auto b = boundaryLoop(mesh, second);
    if (a.size() != b.size() || offset >= b.size()) {
        invalid("Bridge requires matching loop counts and a valid correspondence offset");
    }
    if (std::ranges::any_of(a, [&](auto id) { return std::ranges::find(b, id) != b.end(); })) {
        invalid("Bridge boundaries must be disjoint");
    }
    std::reverse(b.begin() + 1, b.end());
    std::rotate(b.begin(), b.begin() + offset, b.end());
    const auto position = [&](Id id) { return mesh.vertices.at(id).position; };
    const auto displacement = position(b.front()) - position(a.front());
    if (!std::isfinite(displacement.length()) || displacement.length() == 0) {
        invalid("Bridge requires noncoincident boundaries");
    }
    // This contract requires congruent translated loops, which gives non-crossing pairings.
    for (std::size_t i = 1; i < a.size(); ++i) {
        if ((position(b[i]) - position(a[i]) - displacement).length() > displacement.length() * 1e-5f) {
            invalid("Bridge requires congruent translated loops with matching correspondence");
        }
    }
    ModelSelection result{first.mesh, ModelElement::Face, {}};
    for (std::size_t i = 0; i < a.size(); ++i) {
        const auto next = (i + 1) % a.size();
        const auto id = document.addFace(mesh, std::array{a[i], a[next], b[next], b[i]});
        auto& face = mesh.faces.at(id);
        graphics::triangulateFace(mesh, face);
        face.shading = doc::Shading::Flat;
        result.ids.push_back(id);
    }
    document.rebuildEdges(mesh);
    return result;
}

ModelSelection cutQuadStrip(graphics::ModelDocument& document, const ModelSelection& selected) {
    if (selected.element != ModelElement::Edge || selected.ids.size() != 1) {
        invalid("Loop cut requires one boundary edge to seed a quad strip");
    }
    auto& mesh = document.meshes.at(selected.mesh);
    auto edge = selected.ids.front();
    auto adjacent = mesh.facesUsing(edge);
    if (adjacent.size() != 1) invalid("Loop cut requires a boundary seed");
    struct Step { Id face, from, to; };
    std::vector<Step> steps;
    std::vector<Id> crossing{edge};
    std::set<Id> visited;
    for (auto current = adjacent.front();;) {
        const auto& face = mesh.faces.at(current);
        if (face.corners.size() != 4 || !visited.insert(current).second) {
            invalid("Loop cut cannot follow a branching or non-quad strip");
        }
        const auto corner = std::ranges::find(face.corners, edge, &doc::Corner::edge);
        const auto opposite = face.corners[(static_cast<std::size_t>(corner - face.corners.begin()) + 2) % 4].edge;
        steps.push_back({current, edge, opposite});
        crossing.push_back(opposite);
        adjacent = mesh.facesUsing(opposite);
        if (adjacent.size() == 1) break;
        if (adjacent.size() != 2) invalid("Loop cut cannot cross a nonmanifold edge");
        current = adjacent[0] == current ? adjacent[1] : adjacent[0];
        edge = opposite;
    }

    const auto split = subdivideEdges(document, {selected.mesh, ModelElement::Edge, crossing});
    std::map<Id, Id> points;
    for (std::size_t i = 0; i < crossing.size(); ++i) points.emplace(crossing[i], split.ids[i]);
    std::set<std::pair<Id, Id>> inner;
    for (const auto step : steps) {
        auto& retained = mesh.faces.at(step.face);
        auto other = retained;
        const auto a = points.at(step.from), b = points.at(step.to);
        const auto index = indexAt(retained, a);
        const auto& loop = retained.corners;
        if (loop.size() != 6 || loop[(index + 3) % 6].vertex != b) {
            invalid("Loop cut did not create two opposite split points");
        }
        std::vector<doc::Corner> left, right;
        for (unsigned i = 0; i < 4; ++i) {
            left.push_back(loop[(index + i) % 6]);
            right.push_back(loop[(index + 3 + i) % 6]);
        }
        right.front().id = document.allocateId();
        right.back().id = document.allocateId();
        retained.corners = std::move(left);
        other.corners = std::move(right);
        graphics::triangulateFace(mesh, retained);
        graphics::triangulateFace(mesh, other);
        mesh.faces.emplace(document.allocateId(), std::move(other));
        inner.insert(std::minmax(a, b));
    }
    document.rebuildEdges(mesh);
    ModelSelection result{selected.mesh, ModelElement::Edge, {}};
    for (const auto& [id, edge] : mesh.edges) {
        if (inner.contains(std::minmax(edge.a, edge.b))) result.ids.push_back(id);
    }
    return result;
}

namespace {

math::Vec3 areaNormal(const doc::Mesh& mesh, const doc::Face& face) {
    const auto triangles = graphics::triangulateFace(mesh, face);
    const auto point = [&](std::size_t i) { return mesh.vertices.at(face.corners[i].vertex).position; };
    math::Vec3 area{};
    for (const auto& t : triangles) area = area + (point(t[1]) - point(t[0])).cross(point(t[2]) - point(t[0]));
    return area;
}

Id simplifyPatch(graphics::ModelDocument& document, doc::Mesh& mesh, const std::vector<Id>& faces) {
    auto replacement = mesh.faces.at(faces.front());
    replacement.corners.clear();
    std::map<Id, std::vector<doc::Corner>> uses;
    std::set<Id> vertices;
    math::Vec3 area{};
    std::optional<math::Vec3> normal;
    for (const auto id : faces) {
        const auto& face = mesh.faces.at(id);
        if (face.material != replacement.material || face.shading != replacement.shading ||
            face.sortPriority != replacement.sortPriority || face.deformationGroup != replacement.deformationGroup ||
            face.projection || std::ranges::any_of(face.corners, authored)) {
            invalid("Patch simplification requires matching surfaces without authored corner attributes");
        }
        const auto direction = areaNormal(mesh, face);
        if (normal && normal->dot(direction.normalized()) < 0.99999f) {
            invalid("Patch simplification requires coplanar faces with consistent winding");
        }
        normal = direction.normalized();
        area = area + direction;
        for (std::size_t i = 0; i < face.corners.size(); ++i) {
            auto corner = face.corners[i];
            vertices.insert(corner.vertex);
            uses[corner.edge].push_back(corner);
        }
    }
    std::map<Id, Id> successor;
    std::map<Id, doc::Corner> corners;
    for (const auto& [id, adjacent] : uses) {
        const auto& edge = mesh.edges.at(id);
        if (adjacent.size() == 1) {
            const auto& corner = adjacent.front();
            const auto next = edge.a == corner.vertex ? edge.b : edge.a;
            if (!successor.emplace(corner.vertex, next).second) invalid("Patch boundary branches");
            corners.emplace(corner.vertex, corner);
        } else if (adjacent.size() > 2 || adjacent[0].vertex == adjacent[1].vertex ||
                   edge.sharp || edge.seam || mesh.facesUsing(id).size() != 2) {
            invalid("Patch interior must be manifold without seams or sharp edges");
        }
    }
    for (const auto vertex : orientedLoop(successor)) replacement.corners.push_back(corners.at(vertex));
    const auto estimate = areaNormal(mesh, replacement);
    if ((estimate - area).length() > area.length() * 1e-5f) invalid("Replacement polygon does not preserve the selected surface");
    const auto plane = mesh.vertices.at(replacement.corners.front().vertex).position;
    for (const auto id : vertices) {
        const auto offset = mesh.vertices.at(id).position - plane;
        if (std::abs(normal->dot(offset)) > std::max(offset.length(), 1.0f) * 1e-5f) {
            invalid("Patch interior lies outside the replacement plane");
        }
    }
    for (const auto id : faces) mesh.faces.erase(id);
    mesh.faces.emplace(faces.front(), std::move(replacement));
    document.rebuildEdges(mesh);
    return faces.front();
}

}

ModelSelection dissolveEdges(graphics::ModelDocument& document, const ModelSelection& selected) {
    if (selected.element != ModelElement::Edge) invalid("Dissolve requires a selection of interior edges");
    auto& mesh = document.meshes.at(selected.mesh);
    ModelSelection result{selected.mesh, ModelElement::Face, {}};
    for (const auto edge : selected.ids) {
        const auto faces = mesh.facesUsing(edge);
        if (faces.size() != 2) invalid("Dissolve requires two faces along every selected edge");
        const auto& second = mesh.faces.at(faces[1]).corners;
        const auto shared = std::ranges::count_if(mesh.faces.at(faces[0]).corners, [&](const auto& corner) {
            return std::ranges::find(second, corner.edge, &doc::Corner::edge) != second.end();
        });
        if (shared != 1) invalid("Dissolve requires the face pair to share only the selected edge");
        const auto kept = simplifyPatch(document, mesh, faces);
        if (std::ranges::find(result.ids, kept) == result.ids.end()) result.ids.push_back(kept);
    }
    std::erase_if(result.ids, [&](Id id) { return !mesh.faces.contains(id); });
    return result;
}

ModelSelection decimatePlanarFans(graphics::ModelDocument& document, const ModelSelection& selected) {
    if (selected.element != ModelElement::Vertex) invalid("Decimate requires selected interior fan vertices");
    rejectRig(document, selected.mesh);
    auto& mesh = document.meshes.at(selected.mesh);
    ModelSelection result{selected.mesh, ModelElement::Face, {}};
    for (const auto vertex : selected.ids) {
        const auto faces = mesh.facesAt(vertex);
        const auto edges = mesh.edgesAt(vertex);
        if (mesh.vertices.at(vertex).deformationGroup || faces.size() < 3 || faces.size() != edges.size() ||
            std::ranges::any_of(faces, [&](auto id) { return mesh.faces.at(id).corners.size() != 3; }) ||
            std::ranges::any_of(edges, [&](auto id) { return mesh.facesUsing(id).size() != 2; }) ||
            std::ranges::any_of(mesh.projections, [&](const auto& entry) {
                return std::ranges::find(entry.second.basis, vertex) != entry.second.basis.end();
            })) {
            invalid("Decimate requires an unbound interior triangle fan on a planar surface");
        }
        const auto kept = simplifyPatch(document, mesh, faces);
        if (!mesh.edgesAt(vertex).empty()) invalid("Fan is not a simple interior star");
        mesh.vertices.erase(vertex);
        result.ids.push_back(kept);
    }
    return result;
}

ModelSelection splitFaces(graphics::ModelDocument& document, const ModelSelection& selected) {
    if (selected.element != ModelElement::Face) invalid("Split requires a face selection");
    rejectRig(document, selected.mesh);
    auto& mesh = document.meshes.at(selected.mesh);
    const std::set<Id> faces(selected.ids.begin(), selected.ids.end());
    std::set<Id> inside, outside;
    for (const auto& [id, face] : mesh.faces) {
        const bool moved = faces.contains(id);
        if (moved && face.projection) invalid("Split would detach a face from its geometric texture projection");
        auto& references = moved ? inside : outside;
        for (const auto& corner : face.corners) references.insert(corner.vertex);
    }
    std::map<Id, Id> duplicate;
    for (const auto vertex : inside) {
        if (outside.contains(vertex)) {
            const auto copy = document.allocateId();
            mesh.vertices.emplace(copy, mesh.vertices.at(vertex));
            duplicate.emplace(vertex, copy);
        }
    }
    if (duplicate.empty()) invalid("Selected faces are already topologically separate");
    std::map<std::pair<Id, Id>, doc::Edge> flags;
    const auto remap = [&](Id id) { return duplicate.contains(id) ? duplicate.at(id) : id; };
    for (const auto id : selected.ids) {
        auto& face = mesh.faces.at(id);
        for (auto& corner : face.corners) {
            const auto& edge = mesh.edges.at(corner.edge);
            flags.emplace(std::minmax(remap(edge.a), remap(edge.b)), edge);
            corner.vertex = remap(corner.vertex);
        }
    }
    document.rebuildEdges(mesh);
    for (auto& [id, edge] : mesh.edges) {
        if (const auto source = flags.find(std::minmax(edge.a, edge.b)); source != flags.end()) {
            edge.sharp = source->second.sharp;
            edge.seam = source->second.seam;
        }
    }
    return selected;
}

namespace {

bool sameAttributes(const doc::Corner& a, const doc::Corner& b) {
    if (a.color.has_value() != b.color.has_value() || a.normal.has_value() != b.normal.has_value() ||
        a.uv.has_value() != b.uv.has_value()) return false;
    const auto key = [](const auto& corner) {
        const auto c = corner.color.value_or(math::Vec4{});
        const auto n = corner.normal.value_or(math::Vec3{});
        const auto uv = corner.uv.value_or(math::Vec2{});
        return std::array{c.x,c.y,c.z,c.w,n.x,n.y,n.z,uv.x,uv.y};
    };
    return key(a) == key(b);
}

ModelSelection joinVertices(graphics::ModelDocument& document, Id meshId, const std::map<Id, Id>& replacements,
                            const std::map<Id, math::Vec3>& relocated) {
    auto& mesh = document.meshes.at(meshId);
    std::set<Id> touched;
    for (const auto& [removed, target] : replacements) {
        const auto& a = mesh.vertices.at(removed);
        const auto& b = mesh.vertices.at(target);
        if (a.deformationGroup != b.deformationGroup) invalid("Vertex join cannot combine different deformation groups");
        touched.insert(target);
        touched.insert(removed);
    }
    for (const auto& [id, projection] : mesh.projections) {
        if (std::ranges::any_of(projection.basis, [&](auto vertex) { return touched.contains(vertex); })) {
            invalid("Vertex join cannot change a geometric texture projection basis");
        }
    }
    for (const auto& [id, edge] : mesh.edges) {
        if ((edge.sharp || edge.seam) && (touched.contains(edge.a) || touched.contains(edge.b))) {
            invalid("Vertex join cannot erase or combine explicit edge seams and sharp boundaries");
        }
    }
    for (const auto& [id, p] : relocated) mesh.vertices.at(id).position = p;
    std::vector<Id> collapsed;
    for (auto& [id, face] : mesh.faces) {
        if (std::ranges::none_of(face.corners, [&](const auto& corner) { return touched.contains(corner.vertex); })) continue;
        std::vector<doc::Corner> loop;
        for (auto corner : face.corners) {
            if (const auto found = replacements.find(corner.vertex); found != replacements.end()) {
                corner.vertex = found->second;
            }
            if (!loop.empty() && loop.back().vertex == corner.vertex) {
                if (!sameAttributes(loop.back(), corner)) invalid("Vertex join would discard distinct corner attributes");
            } else {
                loop.push_back(corner);
            }
        }
        if (loop.size() > 1 && loop.back().vertex == loop.front().vertex) {
            if (!sameAttributes(loop.front(), loop.back())) invalid("Vertex join would discard distinct corner attributes");
            loop.pop_back();
        }
        if (loop.size() < 3) {
            collapsed.push_back(id);
        } else {
            face.corners = std::move(loop);
            graphics::triangulateFace(mesh, face);
        }
    }
    for (const auto id : collapsed) mesh.faces.erase(id);
    for (const auto& [removed, target] : replacements) mesh.vertices.erase(removed);
    document.rebuildEdges(mesh);
    for (const auto& [id, edge] : mesh.edges) {
        if ((touched.contains(edge.a) || touched.contains(edge.b)) && mesh.facesUsing(id).size() > 2) {
            invalid("Vertex join would create a nonmanifold edge");
        }
    }
    ModelSelection result{meshId, ModelElement::Vertex, {}};
    for (const auto id : touched) {
        if (mesh.vertices.contains(id)) result.ids.push_back(id);
    }
    return result;
}

}

ModelSelection collapseEdges(graphics::ModelDocument& document, const ModelSelection& selected) {
    if (selected.element != ModelElement::Edge) invalid("Collapse requires an edge selection");
    rejectRig(document, selected.mesh);
    const auto& mesh = document.meshes.at(selected.mesh);
    std::map<Id, Id> replacements;
    std::map<Id, math::Vec3> relocated;
    std::set<Id> endpoints;
    for (const auto id : selected.ids) {
        const auto& edge = mesh.edges.at(id);
        const auto [keep, removed] = std::minmax(edge.a, edge.b);
        if (!endpoints.insert(keep).second || !endpoints.insert(removed).second) {
            invalid("Collapse requires disjoint edges");
        }
        const auto a = mesh.vertices.at(keep).position;
        const auto b = mesh.vertices.at(removed).position;
        replacements.emplace(removed, keep);
        relocated.emplace(keep, a * 0.5f + b * 0.5f);
    }
    return joinVertices(document, selected.mesh, replacements, relocated);
}

ModelSelection weldVertices(graphics::ModelDocument& document, const ModelSelection& selected, float distance) {
    if (selected.element != ModelElement::Vertex || !std::isfinite(distance) || distance < 0 ||
        selected.ids.size() > 4096) {
        invalid("Weld requires up to 4096 selected vertices and a finite nonnegative distance");
    }
    rejectRig(document, selected.mesh);
    const auto& mesh = document.meshes.at(selected.mesh);
    auto ids = selected.ids;
    std::ranges::sort(ids);
    std::vector<Id> representatives;
    std::map<Id, Id> replacements;
    for (const auto id : ids) {
        const auto p = mesh.vertices.at(id).position;
        const auto match = std::ranges::find_if(representatives, [&](auto candidate) {
            const auto q = mesh.vertices.at(candidate).position;
            return std::hypot(double(p.x) - q.x, double(p.y) - q.y, double(p.z) - q.z) <= distance;
        });
        if (match == representatives.end()) representatives.push_back(id);
        else replacements.emplace(id, *match);
    }
    if (replacements.empty()) invalid("No vertices are within weld distance");
    return joinVertices(document, selected.mesh, replacements, {});
}

}
