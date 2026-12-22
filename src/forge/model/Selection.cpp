#include "model/ModelOperations.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>
#include <queue>
#include <unordered_map>

#include "session/Validation.h"

namespace eld::forge {
namespace {
using namespace graphics::model;

template<class Range>
auto& named(Range& values, const NamedGeometry& reference) {
    using T = typename Range::value_type;
    if (const auto* id = std::get_if<GeometryId>(&reference)) {
        auto value = std::ranges::find(values, *id, &T::id);
        if (value != values.end()) {
            return *value;
        }
    } else {
        const auto& label = std::get<std::string>(reference);
        auto first = std::ranges::find(values, label, &T::name);
        if (first != values.end()) {
            if (std::ranges::find(std::ranges::subrange(first + 1, values.end()), label, &T::name) != values.end()) {
                throw ForgeError(ErrorKind::Selection, "Geometry name is ambiguous: " + label);
            }
            return *first;
        }
    }
    throw ForgeError(ErrorKind::Selection, "Geometry name or ID does not exist");
}

struct Element {
    std::vector<Id> vertices;
    std::vector<Id> links;
    std::optional<Id> material;
};

std::map<Id, Element> elements(const Mesh& mesh, ElementKind kind) {
    std::map<Id, Element> all;
    switch (kind) {
    case ElementKind::Vertex:
        for (const auto& vertex : mesh.vertices) {
            all.emplace(vertex.id, Element{{vertex.id}, {}, {}});
        }
        for (const auto& edge : mesh.edges) {
            all.at(edge.a).links.push_back(edge.id);
            all.at(edge.b).links.push_back(edge.id);
        }
        break;
    case ElementKind::Edge:
        for (const auto& edge : mesh.edges) {
            all.emplace(edge.id, Element{{edge.a, edge.b}, {edge.a, edge.b}, {}});
        }
        break;
    case ElementKind::Face:
        for (const auto& face : mesh.faces) {
            Element info{.material = face.material};
            for (const auto& corner : face.corners) {
                info.vertices.push_back(corner.vertex);
                info.links.push_back(corner.edge);
            }
            all.emplace(face.id, std::move(info));
        }
        break;
    }
    return all;
}

bool inBounds(math::Vec3 point, const GeometryBounds& bounds) {
    return point.x >= bounds.minimum.x && point.x <= bounds.maximum.x &&
           point.y >= bounds.minimum.y && point.y <= bounds.maximum.y &&
           point.z >= bounds.minimum.z && point.z <= bounds.maximum.z;
}

}

Mesh& meshFor(ModelDraft& draft, const NamedGeometry& reference) {
    return named(draft.document.meshes, reference);
}

Material& materialFor(ModelDraft& draft, const NamedGeometry& reference) {
    return named(draft.document.materials, reference);
}

const ModelSelection& selectionFor(const ModelDraft& draft, const std::string& name, bool requireFaces) {
    const auto found = draft.selections.find(name);
    if (found == draft.selections.end() || found->second.ids.empty() ||
        (requireFaces && found->second.kind != ElementKind::Face)) {
        throw ForgeError(ErrorKind::Selection, "Operation requires a populated selection of the requested kind: " + name);
    }
    return found->second;
}

std::unordered_set<GeometryId> selectedVertices(const Mesh& mesh, const ModelSelection& selection) {
    const auto available = elements(mesh, selection.kind);
    std::unordered_set<Id> result;
    for (const auto element : selection.ids) {
        const auto found = available.find(element);
        if (found == available.end()) {
            throw ForgeError(ErrorKind::Selection, "Selection contains an element removed by a topology edit");
        }
        result.insert(found->second.vertices.begin(), found->second.vertices.end());
    }
    return result;
}

std::vector<Face*> selectedFaces(Mesh& mesh, const ModelSelection& selection) {
    std::vector<Face*> result;
    for (auto& face : mesh.faces) {
        if (std::ranges::binary_search(selection.ids, face.id)) {
            result.push_back(&face);
        }
    }
    if (result.size() != selection.ids.size()) {
        throw ForgeError(ErrorKind::Selection, "Selection contains a face removed by a topology edit");
    }
    return result;
}

ModelSelection queryGeometry(const graphics::ModelDocument& document, const SelectGeometry& command) {
    if (command.name.empty()) {
        throw ForgeError(ErrorKind::Selection, "A geometry selection requires a name");
    }
    const auto& mesh = named(document.meshes, command.mesh);
    const auto available = elements(mesh, command.kind);
    ModelSelection result{mesh.id, command.kind, {}};
    if (const auto* ids = std::get_if<GeometryIds>(&command.query)) {
        result.ids = ids->ids;
        std::ranges::sort(result.ids);
        if (std::ranges::adjacent_find(result.ids) != result.ids.end() ||
            !std::ranges::all_of(result.ids, [&](auto id) { return available.contains(id); })) {
            throw ForgeError(ErrorKind::Selection, "Geometry selection repeats or references a missing element");
        }
    } else if (const auto* connected = std::get_if<ConnectedGeometry>(&command.query)) {
        if (!available.contains(connected->seed)) {
            throw ForgeError(ErrorKind::Selection, "Connected selection seed is missing");
        }
        std::unordered_map<Id, std::vector<Id>> linked;
        for (const auto& [id, info] : available) {
            for (const auto link : info.links) {
                linked[link].push_back(id);
            }
        }
        std::unordered_set<Id> seen{connected->seed};
        std::unordered_set<Id> expanded;
        result.ids.push_back(connected->seed);
        for (std::size_t i = 0; i < result.ids.size(); ++i) {
            for (const auto link : available.at(result.ids[i]).links) {
                if (expanded.insert(link).second) {
                    for (const auto candidate : linked.at(link)) {
                        if (seen.insert(candidate).second) {
                            result.ids.push_back(candidate);
                        }
                    }
                }
            }
        }
        std::ranges::sort(result.ids);
    } else if (const auto* material = std::get_if<GeometryMaterial>(&command.query)) {
        if (command.kind != ElementKind::Face) {
            throw ForgeError(ErrorKind::Selection, "Material selection applies to faces");
        }
        const auto id = named(document.materials, material->material).id;
        for (const auto& [candidate, info] : available) {
            if (info.material == id) {
                result.ids.push_back(candidate);
            }
        }
    } else if (const auto* bounds = std::get_if<GeometryBounds>(&command.query)) {
        if (!inBounds(bounds->minimum, *bounds) || !inBounds(bounds->maximum, *bounds) ||
            !std::isfinite(bounds->minimum.x) || !std::isfinite(bounds->minimum.y) || !std::isfinite(bounds->minimum.z) ||
            !std::isfinite(bounds->maximum.x) || !std::isfinite(bounds->maximum.y) || !std::isfinite(bounds->maximum.z)) {
            throw ForgeError(ErrorKind::Selection, "Geometry bounds are nonfinite or inverted");
        }
        std::unordered_map<Id, math::Vec3> positions;
        for (const auto& vertex : mesh.vertices) {
            positions.emplace(vertex.id, vertex.position);
        }
        for (const auto& [id, info] : available) {
            if (std::ranges::all_of(info.vertices, [&](auto vertex) { return inBounds(positions.at(vertex), *bounds); })) {
                result.ids.push_back(id);
            }
        }
    } else {
        for (const auto& [id, _] : available) {
            result.ids.push_back(id);
        }
    }
    return result;
}

void apply(ModelDraft& draft, const SelectGeometry& command) {
    draft.selections.insert_or_assign(command.name, queryGeometry(draft.document, command));
}

}
