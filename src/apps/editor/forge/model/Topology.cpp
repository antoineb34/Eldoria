#include "model/ModelOperations.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <span>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>

#include "graphics/model/ModelCompileError.h"
#include "session/Validation.h"

namespace eld::forge {
namespace {
using namespace graphics::model;

using VertexLookup = std::unordered_map<Id, Vertex>;

VertexLookup vertices(const Mesh& mesh) {
    VertexLookup result;
    for (const auto& vertex : mesh.vertices) {
        result.emplace(vertex.id, vertex);
    }
    return result;
}

std::unordered_set<Id> usedEdges(const Mesh& mesh) {
    std::unordered_set<Id> used;
    for (const auto& face : mesh.faces) {
        for (const auto& corner : face.corners) {
            used.insert(corner.edge);
        }
    }
    return used;
}

void reconnect(graphics::ModelDocument& document, Mesh& mesh, const std::unordered_set<Id>& oldUsed) {
    connectFaces(document, mesh);
    const auto stillUsed = usedEdges(mesh);
    std::erase_if(mesh.edges, [&](const auto& edge) {
        return oldUsed.contains(edge.id) && !stillUsed.contains(edge.id);
    });
}

std::optional<std::uint8_t> group(const Face& face, const VertexLookup& byId) {
    const auto first = byId.at(face.corners.front().vertex).nativeGroup;
    for (const auto& corner : face.corners) {
        if (byId.at(corner.vertex).nativeGroup != first) {
            throw ForgeError(ErrorKind::Operation, "New interior vertices require one shared native vertex group");
        }
    }
    return first;
}

math::Vec3 center(const Face& face, const VertexLookup& byId) {
    math::Vec3 sum{};
    for (const auto& corner : face.corners) {
        sum = sum + byId.at(corner.vertex).position;
    }
    return sum * (1.0f / face.corners.size());
}

void requireConvex(const Face& face, const VertexLookup& byId) {
    math::Vec3 direction{};
    for (std::size_t i = 0; i < face.corners.size(); ++i) {
        const auto a = byId.at(face.corners[i].vertex).position;
        const auto b = byId.at(face.corners[(i + 1) % face.corners.size()].vertex).position;
        const auto c = byId.at(face.corners[(i + 2) % face.corners.size()].vertex).position;
        const auto cross = (b - a).cross(c - b);
        if (cross.length() == 0) {
            continue;
        }
        if (direction.length() == 0) {
            direction = cross;
        } else if (direction.dot(cross) <= 0) {
            throw ForgeError(ErrorKind::Operation, "Inset and subdivision require convex faces");
        }
    }
    if (direction.length() == 0) {
        throw ForgeError(ErrorKind::Operation, "Topology edit requires nondegenerate faces");
    }
}

template<class T>
std::optional<T> average(const Face& face, std::optional<T> Corner::* member) {
    if (std::ranges::none_of(face.corners, [&](const auto& corner) { return (corner.*member).has_value(); })) {
        return {};
    }
    T sum{};
    for (const auto& corner : face.corners) {
        const auto value = corner.*member;
        if (!value) {
            throw ForgeError(ErrorKind::Operation, "Subdivision requires consistent corner attributes");
        }
        sum.x += value->x;
        sum.y += value->y;
        if constexpr (!std::is_same_v<T, math::Vec2>) {
            sum.z += value->z;
        }
        if constexpr (std::is_same_v<T, math::Vec4>) {
            sum.w += value->w;
        }
    }
    const auto count = float(face.corners.size());
    sum.x /= count;
    sum.y /= count;
    if constexpr (!std::is_same_v<T, math::Vec2>) {
        sum.z /= count;
    }
    if constexpr (std::is_same_v<T, math::Vec4>) {
        sum.w /= count;
    }
    return sum;
}

Face fromLoop(graphics::ModelDocument& document, std::span<const Id> loop) {
    Face face{.id = document.allocateId(), .shading = Shading::Flat};
    for (const auto id : loop) {
        face.corners.push_back({document.allocateId(), id, 0});
    }
    return face;
}

void checkLoop(const Mesh& mesh, std::span<const Id> loop) {
    if (loop.size() < 3) {
        throw ForgeError(ErrorKind::Operation, "A face loop requires at least three vertices");
    }
    std::unordered_set<Id> unique;
    for (const auto id : loop) {
        if (std::ranges::find(mesh.vertices, id, &Vertex::id) == mesh.vertices.end() || !unique.insert(id).second) {
            throw ForgeError(ErrorKind::Selection, "Face loop repeats or references a missing vertex");
        }
    }
}

void prune(ModelDraft& draft, const Mesh& mesh) {
    for (auto& [_, selection] : draft.selections) {
        if (selection.mesh != mesh.id) {
            continue;
        }
        if (selection.kind == ElementKind::Edge) {
            std::unordered_set<Id> existing;
            for (const auto& edge : mesh.edges) {
                existing.insert(edge.id);
            }
            std::erase_if(selection.ids, [&](auto id) { return !existing.contains(id); });
        } else if (selection.kind == ElementKind::Face) {
            std::unordered_set<Id> existing;
            for (const auto& face : mesh.faces) {
                existing.insert(face.id);
            }
            std::erase_if(selection.ids, [&](auto id) { return !existing.contains(id); });
        }
    }
}

}

void requireIndependentTopology(const graphics::ModelDocument& document, const Mesh& mesh) {
    if (std::ranges::any_of(document.skins, [&](const auto& skin) { return skin.mesh == mesh.id; })) {
        throw ForgeError(ErrorKind::Operation, "Topology edits on weighted meshes require a skin editing policy");
    }
}

void apply(ModelDraft& draft, const ExtrudeFaces& command) {
    const auto& selection = selectionFor(draft, command.selection, true);
    auto& mesh = meshFor(draft, selection.mesh);
    auto& document = draft.document;
    requireIndependentTopology(document, mesh);
    if (command.offset.x == 0 && command.offset.y == 0 && command.offset.z == 0) {
        throw ForgeError(ErrorKind::Operation, "Extrude requires a nonzero offset");
    }
    const auto oldEdges = usedEdges(mesh);
    const auto originalVertices = vertices(mesh);
    const auto faces = selectedFaces(mesh, selection);

    struct HalfEdge {
        Id from;
        Id to;
        const Face* face;
    };
    std::map<Id, std::vector<HalfEdge>> edgeUses;
    std::unordered_map<Id, Id> caps;
    for (const auto* face : faces) {
        for (std::size_t i = 0; i < face->corners.size(); ++i) {
            const auto& corner = face->corners[i];
            const auto next = face->corners[(i + 1) % face->corners.size()].vertex;
            edgeUses[corner.edge].push_back({corner.vertex, next, face});
            auto [entry, inserted] = caps.try_emplace(corner.vertex, 0);
            if (inserted) {
                entry->second = document.allocateId();
                const auto& vertex = originalVertices.at(corner.vertex);
                mesh.vertices.push_back({entry->second, vertex.position + command.offset, vertex.nativeGroup});
            }
        }
    }

    std::vector<Face> sides;
    std::unordered_map<Id, unsigned> boundaryUses;
    for (const auto& [_, uses] : edgeUses) {
        const auto& edge = uses.front();
        if (uses.size() > 2 || (uses.size() == 2 && (edge.from != uses.back().to || edge.to != uses.back().from))) {
            throw ForgeError(ErrorKind::Operation, "Extrude requires consistently oriented manifold faces");
        }
        if (uses.size() == 1) {
            ++boundaryUses[edge.from];
            ++boundaryUses[edge.to];
            const std::array loop{edge.from, edge.to, caps.at(edge.to), caps.at(edge.from)};
            auto side = fromLoop(document, loop);
            side.material = edge.face->material;
            side.nativeGroup = edge.face->nativeGroup;
            side.nativePriority = edge.face->nativePriority;
            if (side.material && materialFor(draft, *side.material).baseColorTexture) {
                constexpr std::array<math::Vec2, 4> uv{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
                for (std::size_t i = 0; i < uv.size(); ++i) {
                    side.corners[i].uv = uv[i];
                }
            }
            sides.push_back(std::move(side));
        }
    }
    if (sides.empty() || !std::ranges::all_of(boundaryUses, [](const auto& entry) { return entry.second == 2; })) {
        throw ForgeError(ErrorKind::Operation, "Extrude requires closed manifold boundary loops");
    }

    for (auto* face : faces) {
        for (auto& corner : face->corners) {
            corner.vertex = caps.at(corner.vertex);
        }
    }
    for (auto& side : sides) {
        mesh.faces.push_back(std::move(side));
    }
    reconnect(document, mesh, oldEdges);
    prune(draft, mesh);
}

void apply(ModelDraft& draft, const InsetFaces& command) {
    if (!(command.fraction > 0 && command.fraction < 1)) {
        throw ForgeError(ErrorKind::Operation, "Inset fraction must be strictly between zero and one");
    }
    const auto& selection = selectionFor(draft, command.selection, true);
    auto& mesh = meshFor(draft, selection.mesh);
    auto& document = draft.document;
    requireIndependentTopology(document, mesh);
    const auto oldEdges = usedEdges(mesh);
    const auto original = vertices(mesh);
    std::unordered_set<Id> visited;
    std::vector<Face> bands;
    for (auto* face : selectedFaces(mesh, selection)) {
        requireConvex(*face, original);
        const auto middle = center(*face, original);
        const auto uvCenter = average(*face, &Corner::uv);
        const auto outer = face->corners;
        for (auto& corner : face->corners) {
            if (!visited.insert(corner.vertex).second) {
                throw ForgeError(ErrorKind::Operation, "Inset requires faces with disjoint vertex loops");
            }
            const auto vertex = original.at(corner.vertex);
            corner.vertex = document.allocateId();
            mesh.vertices.push_back({corner.vertex, vertex.position + (middle - vertex.position) * command.fraction,
                vertex.nativeGroup});
            if (uvCenter) {
                corner.uv->x += (uvCenter->x - corner.uv->x) * command.fraction;
                corner.uv->y += (uvCenter->y - corner.uv->y) * command.fraction;
            }
        }
        for (std::size_t i = 0; i < outer.size(); ++i) {
            const auto next = (i + 1) % outer.size();
            Face band = *face;
            band.id = document.allocateId();
            band.corners = {outer[i], outer[next], face->corners[next], face->corners[i]};
            for (auto& corner : band.corners) {
                corner.id = document.allocateId();
            }
            bands.push_back(std::move(band));
        }
    }
    for (auto& band : bands) {
        mesh.faces.push_back(std::move(band));
    }
    reconnect(document, mesh, oldEdges);
    prune(draft, mesh);
}

void apply(ModelDraft& draft, const SubdivideFaces& command) {
    const auto& selection = selectionFor(draft, command.selection, true);
    auto& mesh = meshFor(draft, selection.mesh);
    auto& document = draft.document;
    requireIndependentTopology(document, mesh);
    const auto oldEdges = usedEdges(mesh);
    const auto original = vertices(mesh);
    std::vector<Face> added;
    for (auto* face : selectedFaces(mesh, selection)) {
        requireConvex(*face, original);
        const Id vertex = document.allocateId();
        const Corner interior{.id = 0, .vertex = vertex, .edge = 0, .uv = average(*face, &Corner::uv),
            .normal = average(*face, &Corner::normal), .color = average(*face, &Corner::color)};
        mesh.vertices.push_back({vertex, center(*face, original), group(*face, original)});
        const auto previous = *face;
        std::unordered_set<Id> seen;
        for (std::size_t i = 0; i < previous.corners.size(); ++i) {
            Face part = previous;
            part.id = i == 0 ? previous.id : document.allocateId();
            part.corners = {previous.corners[i], previous.corners[(i + 1) % previous.corners.size()], interior};
            for (auto& corner : part.corners) {
                if (corner.id == 0 || !seen.insert(corner.id).second) {
                    corner.id = document.allocateId();
                }
            }
            if (i == 0) {
                *face = std::move(part);
            } else {
                added.push_back(std::move(part));
            }
        }
    }
    for (auto& part : added) {
        mesh.faces.push_back(std::move(part));
    }
    reconnect(document, mesh, oldEdges);
    prune(draft, mesh);
}

void apply(ModelDraft& draft, const TriangulateFaces& command) {
    const auto& selection = selectionFor(draft, command.selection, true);
    auto& mesh = meshFor(draft, selection.mesh);
    auto& document = draft.document;
    const auto oldEdges = usedEdges(mesh);
    std::vector<Face> result;
    for (const auto& face : mesh.faces) {
        if (!std::ranges::binary_search(selection.ids, face.id)) {
            result.push_back(face);
            continue;
        }
        std::unordered_set<Id> seen;
        for (const auto& triangle : graphics::triangulate(mesh, face)) {
            Face part = face;
            if (!seen.empty()) {
                part.id = document.allocateId();
            }
            part.corners.clear();
            for (const auto index : triangle) {
                auto corner = face.corners[index];
                if (!seen.insert(corner.id).second) {
                    corner.id = document.allocateId();
                }
                part.corners.push_back(corner);
            }
            result.push_back(std::move(part));
        }
    }
    mesh.faces = std::move(result);
    reconnect(document, mesh, oldEdges);
    prune(draft, mesh);
}

void apply(ModelDraft& draft, const DeleteFaces& command) {
    const auto& selection = selectionFor(draft, command.selection, true);
    auto& mesh = meshFor(draft, selection.mesh);
    const auto oldEdges = usedEdges(mesh);
    std::erase_if(mesh.faces, [&](const auto& face) { return std::ranges::binary_search(selection.ids, face.id); });
    reconnect(draft.document, mesh, oldEdges);
    prune(draft, mesh);
}

void apply(ModelDraft& draft, const FillFace& command) {
    auto& mesh = meshFor(draft, command.mesh);
    checkLoop(mesh, command.loop);
    mesh.faces.push_back(fromLoop(draft.document, command.loop));
    connectFaces(draft.document, mesh);
}

void apply(ModelDraft& draft, const BridgeLoops& command) {
    auto& mesh = meshFor(draft, command.mesh);
    checkLoop(mesh, command.first);
    checkLoop(mesh, command.second);
    if (command.first.size() != command.second.size() || std::ranges::any_of(command.first, [&](auto id) {
        return std::ranges::find(command.second, id) != command.second.end();
    })) {
        throw ForgeError(ErrorKind::Operation, "Bridge requires disjoint loops with matching counts and explicit correspondence");
    }
    for (std::size_t i = 0; i < command.first.size(); ++i) {
        const auto next = (i + 1) % command.first.size();
        const std::array loop{command.first[i], command.first[next], command.second[next], command.second[i]};
        mesh.faces.push_back(fromLoop(draft.document, loop));
    }
    connectFaces(draft.document, mesh);
}

namespace {

template<class T>
bool sameAttribute(const std::optional<T>& a, const std::optional<T>& b) {
    if (!a || !b) {
        return bool(a) == bool(b);
    }
    if (a->x != b->x || a->y != b->y) {
        return false;
    }
    if constexpr (!std::is_same_v<T, math::Vec2>) {
        if (a->z != b->z) {
            return false;
        }
    }
    if constexpr (std::is_same_v<T, math::Vec4>) {
        return a->w == b->w;
    }
    return true;
}

bool sameAttributes(const Corner& a, const Corner& b) {
    return sameAttribute(a.uv, b.uv) && sameAttribute(a.normal, b.normal) && sameAttribute(a.color, b.color);
}

template<class T>
std::optional<T> interpolate(const std::optional<T>& a, const std::optional<T>& b, float t) {
    if (bool(a) != bool(b)) {
        throw ForgeError(ErrorKind::Operation, "Edge split requires consistent corner attributes");
    }
    if (!a) {
        return std::nullopt;
    }
    T value{};
    value.x = std::lerp(a->x, b->x, t);
    value.y = std::lerp(a->y, b->y, t);
    if constexpr (!std::is_same_v<T, math::Vec2>) {
        value.z = std::lerp(a->z, b->z, t);
    }
    if constexpr (std::is_same_v<T, math::Vec4>) {
        value.w = std::lerp(a->w, b->w, t);
    }
    return value;
}

const Edge& singleEdge(const Mesh& mesh, const ModelSelection& selection) {
    if (selection.kind != ElementKind::Edge || selection.ids.size() != 1) {
        throw ForgeError(ErrorKind::Selection, "Operation requires one selected edge");
    }
    const auto found = std::ranges::find(mesh.edges, selection.ids.front(), &Edge::id);
    if (found == mesh.edges.end() || found->a == found->b) {
        throw ForgeError(ErrorKind::Selection, "Selected edge is missing or collapsed");
    }
    return *found;
}

void weld(ModelDraft& draft, Mesh& mesh, const std::unordered_set<Id>& merge, Id survivor,
          std::optional<float> maxDistance) {
    requireIndependentTopology(draft.document, mesh);
    if (!merge.contains(survivor) || merge.size() <= 1) {
        throw ForgeError(ErrorKind::Selection, "Weld requires a selected survivor and other selected vertices");
    }
    const auto saved = vertices(mesh);
    const auto target = saved.at(survivor);
    for (const auto id : merge) {
        const auto& source = saved.at(id);
        if (source.nativeGroup != target.nativeGroup ||
            (maxDistance && (target.position - source.position).length() > *maxDistance)) {
            throw ForgeError(ErrorKind::Operation, "Weld would merge different native skin groups or exceed its distance");
        }
    }

    const auto replace = [&](Id& vertex) {
        if (merge.contains(vertex)) vertex = survivor;
    };
    for (auto& projection : mesh.projections) {
        const std::unordered_set<Id> before(projection.vertices.begin(), projection.vertices.end());
        for (auto& vertex : projection.vertices) {
            replace(vertex);
        }
        const std::unordered_set<Id> after(projection.vertices.begin(), projection.vertices.end());
        if (after.size() != before.size()) {
            throw ForgeError(ErrorKind::Operation, "Weld would collapse a texture projection basis");
        }
    }
    const auto oldEdges = usedEdges(mesh);
    std::vector<Face> preserved;
    for (auto& face : mesh.faces) {
        std::vector<Corner> loop;
        for (auto corner : face.corners) {
            replace(corner.vertex);
            if (!loop.empty() && loop.back().vertex == corner.vertex && corner.vertex == survivor) {
                if (!sameAttributes(loop.back(), corner)) {
                    throw ForgeError(ErrorKind::Operation, "Weld would erase a corner attribute seam");
                }
            } else {
                loop.push_back(corner);
            }
        }
        if (loop.size() > 1 && loop.front().vertex == survivor && loop.back().vertex == survivor) {
            if (!sameAttributes(loop.front(), loop.back())) {
                throw ForgeError(ErrorKind::Operation, "Weld would erase a corner attribute seam");
            }
            loop.pop_back();
        }
        if (loop.size() < 3) {
            if (maxDistance) {
                throw ForgeError(ErrorKind::Operation, "Weld would delete a face. Use explicit edge collapse");
            }
            continue;
        }
        if (std::ranges::count(loop, survivor, &Corner::vertex) > 1) {
            throw ForgeError(ErrorKind::Operation, "Weld would leave a self-touching face loop");
        }
        face.corners = std::move(loop);
        preserved.push_back(std::move(face));
    }
    mesh.faces = std::move(preserved);

    std::map<std::pair<Id, Id>, std::pair<Edge, bool>> edges;
    std::unordered_map<Id, Id> retained;
    std::vector<Edge> result;
    for (auto edge : mesh.edges) {
        const auto previous = edge;
        replace(edge.a);
        replace(edge.b);
        if (edge.a == edge.b && edge.a == survivor) {
            continue;
        }
        const bool modified = edge.a != previous.a || edge.b != previous.b;
        const auto [found, inserted] = edges.try_emplace(std::minmax(edge.a, edge.b), edge, modified);
        const auto& [canonical, canonicalModified] = found->second;
        const bool combine = !inserted && (modified || canonicalModified);
        if (combine && (canonical.sharp != edge.sharp || canonical.seam != edge.seam)) {
            throw ForgeError(ErrorKind::Operation, "Weld would merge edges with different annotations");
        }
        retained.emplace(edge.id, combine ? canonical.id : edge.id);
        if (!combine) {
            result.push_back(edge);
        }
    }
    mesh.edges = std::move(result);
    for (auto& face : mesh.faces) {
        for (auto& corner : face.corners) {
            if (const auto edge = retained.find(corner.edge); edge != retained.end()) {
                corner.edge = edge->second;
            }
        }
    }
    std::erase_if(mesh.vertices, [&](const auto& vertex) { return vertex.id != survivor && merge.contains(vertex.id); });
    reconnect(draft.document, mesh, oldEdges);
    prune(draft, mesh);
    for (auto& [_, selection] : draft.selections) {
        if (selection.mesh == mesh.id && selection.kind == ElementKind::Vertex) {
            std::erase_if(selection.ids, [&](auto id) { return id != survivor && merge.contains(id); });
        }
    }
}

}

namespace {

struct Split {
    Id from;
    Id midpoint;
};

std::unordered_map<Id, Split> splitEdges(graphics::ModelDocument& document, Mesh& mesh,
                                         const std::vector<Id>& edges, float fraction) {
    const auto byId = vertices(mesh);
    std::unordered_map<Id, Split> split;
    std::vector<Edge> appended;
    for (auto& edge : mesh.edges) {
        if (!std::ranges::binary_search(edges, edge.id)) {
            continue;
        }
        const auto& a = byId.at(edge.a);
        const auto& b = byId.at(edge.b);
        if (edge.a == edge.b || a.nativeGroup != b.nativeGroup) {
            throw ForgeError(ErrorKind::Operation, "Edge split requires distinct endpoints in one native vertex group");
        }
        const auto id = document.allocateId();
        const auto point = a.position + (b.position - a.position) * fraction;
        mesh.vertices.push_back({id, point, a.nativeGroup});
        split.emplace(edge.id, Split{edge.a, id});
        appended.push_back({document.allocateId(), id, edge.b, edge.sharp, edge.seam});
        edge.b = id;
    }
    if (split.size() != edges.size()) {
        throw ForgeError(ErrorKind::Selection, "Selection contains an edge removed by a topology edit");
    }
    mesh.edges.insert(mesh.edges.end(), appended.begin(), appended.end());
    for (auto& face : mesh.faces) {
        std::vector<Corner> loop;
        for (std::size_t i = 0; i < face.corners.size(); ++i) {
            const auto& a = face.corners[i];
            loop.push_back(a);
            const auto found = split.find(a.edge);
            if (found == split.end()) {
                continue;
            }
            const auto& b = face.corners[(i + 1) % face.corners.size()];
            const auto t = a.vertex == found->second.from ? fraction : 1 - fraction;
            loop.push_back({document.allocateId(), found->second.midpoint, 0,
                interpolate(a.uv, b.uv, t), interpolate(a.normal, b.normal, t), interpolate(a.color, b.color, t)});
        }
        face.corners = std::move(loop);
    }
    connectFaces(document, mesh);
    return split;
}

}

void apply(ModelDraft& draft, const SplitEdges& command) {
    if (!(command.fraction > 0 && command.fraction < 1)) {
        throw ForgeError(ErrorKind::Operation, "Edge split fraction must be strictly between zero and one");
    }
    const auto& selection = selectionFor(draft, command.selection);
    if (selection.kind != ElementKind::Edge) {
        throw ForgeError(ErrorKind::Selection, "Edge split requires selected edges");
    }
    auto& mesh = meshFor(draft, selection.mesh);
    requireIndependentTopology(draft.document, mesh);
    splitEdges(draft.document, mesh, selection.ids, command.fraction);
}

void apply(ModelDraft& draft, const DissolveEdge& command) {
    const auto& selection = selectionFor(draft, command.selection);
    auto& mesh = meshFor(draft, selection.mesh);
    const auto& edge = singleEdge(mesh, selection);
    if (edge.seam || edge.sharp) {
        throw ForgeError(ErrorKind::Operation, "Dissolve would erase a marked seam or sharp edge");
    }
    const auto oldEdges = usedEdges(mesh);
    std::vector<std::pair<Face*, std::size_t>> uses;
    for (auto& face : mesh.faces) {
        for (std::size_t i = 0; i < face.corners.size(); ++i) {
            if (face.corners[i].edge == edge.id) {
                uses.emplace_back(&face, i);
            }
        }
    }
    if (uses.size() != 2 || uses[0].first == uses[1].first) {
        throw ForgeError(ErrorKind::Operation, "Dissolve requires two adjacent faces");
    }
    const auto [first, a] = uses[0];
    const auto [second, b] = uses[1];
    const auto aNext = (a + 1) % first->corners.size();
    const auto bNext = (b + 1) % second->corners.size();
    if (first->material != second->material || first->shading != second->shading ||
        first->nativePriority != second->nativePriority || first->nativeGroup != second->nativeGroup ||
        first->textureProjection != second->textureProjection ||
        first->corners[a].vertex != second->corners[bNext].vertex ||
        second->corners[b].vertex != first->corners[aNext].vertex ||
        !sameAttributes(first->corners[a], second->corners[bNext]) ||
        !sameAttributes(second->corners[b], first->corners[aNext])) {
        throw ForgeError(ErrorKind::Operation, "Adjacent faces have incompatible orientation or attributes");
    }
    std::vector<Corner> loop;
    for (std::size_t i = 0; i < first->corners.size(); ++i) {
        loop.push_back(first->corners[(aNext + i) % first->corners.size()]);
    }
    for (std::size_t i = 1; i + 1 < second->corners.size(); ++i) {
        loop.push_back(second->corners[(bNext + i) % second->corners.size()]);
    }
    std::unordered_set<Id> unique;
    for (const auto& corner : loop) {
        if (!unique.insert(corner.vertex).second) {
            throw ForgeError(ErrorKind::Operation, "Dissolve would create a self-touching polygon");
        }
    }
    first->corners = std::move(loop);
    const auto removed = second->id;
    std::erase_if(mesh.faces, [&](const auto& face) { return face.id == removed; });
    reconnect(draft.document, mesh, oldEdges);
    prune(draft, mesh);
}

void apply(ModelDraft& draft, const WeldVertices& command) {
    const auto& selection = selectionFor(draft, command.selection);
    if (selection.kind != ElementKind::Vertex || !std::isfinite(command.maxDistance) || command.maxDistance < 0) {
        throw ForgeError(ErrorKind::Selection, "Weld requires a vertex selection and nonnegative maximum distance");
    }
    auto& mesh = meshFor(draft, selection.mesh);
    weld(draft, mesh, selectedVertices(mesh, selection), command.survivor, command.maxDistance);
}

void apply(ModelDraft& draft, const CollapseEdge& command) {
    const auto& selection = selectionFor(draft, command.selection);
    auto& mesh = meshFor(draft, selection.mesh);
    const auto& edge = singleEdge(mesh, selection);
    weld(draft, mesh, {edge.a, edge.b}, command.survivor, std::nullopt);
}

void apply(ModelDraft& draft, const BevelFaces& command) {
    if (!(command.depth > 0) || !std::isfinite(command.depth)) {
        throw ForgeError(ErrorKind::Operation, "Bevel depth must be finite and positive");
    }
    const auto& selection = selectionFor(draft, command.selection, true);
    auto& mesh = meshFor(draft, selection.mesh);
    const auto byId = vertices(mesh);
    std::unordered_map<Id, math::Vec3> lower;
    for (const auto* face : selectedFaces(mesh, selection)) {
        const auto& origin = byId.at(face->corners.front().vertex).position;
        math::Vec3 normal{};
        for (const auto& triangle : graphics::triangulate(mesh, *face)) {
            const auto a = byId.at(face->corners[triangle[0]].vertex).position;
            const auto b = byId.at(face->corners[triangle[1]].vertex).position;
            const auto c = byId.at(face->corners[triangle[2]].vertex).position;
            normal = normal + (b - a).cross(c - a);
        }
        if (normal.length() == 0 || !std::isfinite(normal.length())) {
            throw ForgeError(ErrorKind::Operation, "Bevel requires planar, nondegenerate faces");
        }
        normal = normal.normalized();
        for (const auto& corner : face->corners) {
            const auto point = byId.at(corner.vertex).position;
            if (std::abs((point - origin).dot(normal)) > 0.0001f) {
                throw ForgeError(ErrorKind::Operation, "Bevel requires planar faces");
            }
            lower.emplace(corner.vertex, point - normal * command.depth);
        }
    }
    apply(draft, InsetFaces{command.selection, command.inset});
    for (auto& vertex : mesh.vertices) {
        if (const auto position = lower.find(vertex.id); position != lower.end()) {
            vertex.position = position->second;
        }
    }
}

void apply(ModelDraft& draft, const LoopCut& command) {
    const auto& selection = selectionFor(draft, command.selection);
    auto& mesh = meshFor(draft, selection.mesh);
    auto& document = draft.document;
    requireIndependentTopology(document, mesh);
    const auto seed = singleEdge(mesh, selection).id;
    std::unordered_map<Id, std::vector<std::pair<Face*, std::size_t>>> incidence;
    for (auto& face : mesh.faces) {
        for (std::size_t i = 0; i < face.corners.size(); ++i) {
            incidence[face.corners[i].edge].emplace_back(&face, i);
        }
    }
    if (!incidence.contains(seed)) {
        throw ForgeError(ErrorKind::Operation, "Loop cut requires an edge used by a quad");
    }

    std::vector<Id> queue{seed};
    std::unordered_set<Id> visited{seed};
    std::unordered_map<Id, std::pair<Id, Id>> paths;
    for (std::size_t at = 0; at < queue.size(); ++at) {
        const auto edge = queue[at];
        const auto& incident = incidence.at(edge);
        if (incident.size() > 2) {
            throw ForgeError(ErrorKind::Operation, "Loop cut cannot cross nonmanifold edges");
        }
        for (const auto& [face, corner] : incident) {
            if (face->corners.size() != 4) {
                throw ForgeError(ErrorKind::Operation, "Loop cut requires a continuous quad strip");
            }
            const auto opposite = face->corners[(corner + 2) % 4].edge;
            const std::pair<Id, Id> pair = std::minmax(edge, opposite);
            const auto [path, inserted] = paths.emplace(face->id, pair);
            if (!inserted && path->second != pair) {
                throw ForgeError(ErrorKind::Operation, "Loop cut crosses its own path");
            }
            if (visited.insert(opposite).second) {
                queue.push_back(opposite);
            }
        }
    }

    std::ranges::sort(queue);
    const auto split = splitEdges(document, mesh, queue, 0.5f);
    std::vector<Face> output;
    for (auto& face : mesh.faces) {
        const auto path = paths.find(face.id);
        if (path == paths.end()) {
            output.push_back(std::move(face));
            continue;
        }
        const auto firstMidpoint = split.at(path->second.first).midpoint;
        const auto secondMidpoint = split.at(path->second.second).midpoint;
        auto first = std::ranges::find(face.corners, firstMidpoint, &Corner::vertex) - face.corners.begin();
        auto second = std::ranges::find(face.corners, secondMidpoint, &Corner::vertex) - face.corners.begin();
        if (second < first) {
            std::swap(first, second);
        }
        Face a = face, b = face;
        a.corners.assign(face.corners.begin() + first, face.corners.begin() + second + 1);
        b.id = document.allocateId();
        b.corners.assign(face.corners.begin() + second, face.corners.end());
        b.corners.insert(b.corners.end(), face.corners.begin(), face.corners.begin() + first + 1);
        b.corners.front().id = document.allocateId();
        b.corners.back().id = document.allocateId();
        output.push_back(std::move(a));
        output.push_back(std::move(b));
    }
    mesh.faces = std::move(output);
    connectFaces(document, mesh);
}

namespace {

using SurfaceEdges = std::map<std::pair<Id, Id>, std::vector<std::pair<bool, std::optional<Id>>>>;

SurfaceEdges triangleEdges(const Mesh& mesh) {
    SurfaceEdges edges;
    for (const auto& face : mesh.faces) {
        if (face.corners.size() != 3) {
            throw ForgeError(ErrorKind::Operation, "Decimation requires a closed triangulated mesh");
        }
        for (std::size_t i = 0; i < 3; ++i) {
            const auto a = face.corners[i].vertex, b = face.corners[(i + 1) % 3].vertex;
            edges[std::minmax(a, b)].emplace_back(a < b, face.material);
        }
    }
    if (mesh.faces.size() < 4 || !std::ranges::all_of(edges, [](const auto& edge) {
        const auto& incidence = edge.second;
        return incidence.size() == 2 && incidence[0].first != incidence[1].first;
    })) {
        throw ForgeError(ErrorKind::Operation, "Decimation requires consistently oriented manifold triangles");
    }
    return edges;
}

std::unordered_map<Id, math::Vec3> faceNormals(const Mesh& mesh) {
    const auto points = vertices(mesh);
    std::unordered_map<Id, math::Vec3> normals;
    for (const auto& face : mesh.faces) {
        const auto a = points.at(face.corners[0].vertex).position;
        const auto b = points.at(face.corners[1].vertex).position;
        const auto c = points.at(face.corners[2].vertex).position;
        const auto cross = (b - a).cross(c - a);
        if (!(cross.length() > 0) || !std::isfinite(cross.length())) {
            throw ForgeError(ErrorKind::Operation, "Decimation would collapse a surviving triangle");
        }
        normals.emplace(face.id, cross.normalized());
    }
    return normals;
}

}

void apply(ModelDraft& draft, const DecimateMesh& command) {
    const auto meshId = meshFor(draft, command.mesh).id;
    if (command.maximumFaces < 4) {
        throw ForgeError(ErrorKind::Operation, "Closed mesh decimation requires a target of at least four faces");
    }
    while (meshFor(draft, meshId).faces.size() > command.maximumFaces) {
        const auto& mesh = meshFor(draft, meshId);
        const auto edges = triangleEdges(mesh);
        const auto normals = faceNormals(mesh);
        const auto points = vertices(mesh);
        std::vector<std::pair<float, Edge>> candidates;
        for (const auto& edge : mesh.edges) {
            const auto incidence = edges.find(std::minmax(edge.a, edge.b));
            if (edge.sharp || edge.seam || incidence == edges.end() ||
                incidence->second[0].second != incidence->second[1].second) {
                continue;
            }
            candidates.emplace_back((points.at(edge.a).position - points.at(edge.b).position).length(), edge);
        }
        std::ranges::sort(candidates, [](const auto& a, const auto& b) {
            return a.first == b.first ? a.second.id < b.second.id : a.first < b.first;
        });

        bool changed = false;
        for (const auto& [_, edge] : candidates) {
            auto candidate = draft;
            auto& reduced = meshFor(candidate, meshId);
            try {
                weld(candidate, reduced, {edge.a, edge.b}, edge.a, std::nullopt);
                triangleEdges(reduced);
                const auto resultNormals = faceNormals(reduced);
                if (!std::ranges::all_of(resultNormals, [&](const auto& entry) {
                    return normals.at(entry.first).dot(entry.second) > 0;
                })) {
                    continue;
                }
                candidate.document.validate();
            } catch (const ForgeError&) {
                continue;
            } catch (const graphics::ModelCompileError&) {
                continue;
            }
            draft = std::move(candidate);
            changed = true;
            break;
        }
        if (!changed) {
            throw ForgeError(ErrorKind::Operation, "No safe edge collapse can reach the decimation target");
        }
    }
}

}
