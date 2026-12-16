#include "ModelUv.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <set>

#include "model/TriangulateFace.h"
#include "session/Validation.h"

namespace eld::forge {
namespace {

namespace doc = graphics::model_document;
using Id = graphics::ModelElementId;

doc::Mesh& faceMesh(graphics::ModelDocument& document, const ModelSelection& selection) {
    if (selection.element != ModelElement::Face) {
        throw ForgeError(ErrorKind::Selection, "UV operations require selected faces");
    }
    return document.meshes.at(selection.mesh);
}

}

void projectUv(graphics::ModelDocument& document, const ModelSelection& selection, const model_command::ProjectUv& projection) {
    auto& mesh = faceMesh(document, selection);
    if (projection.axis > 2 || !std::isfinite(projection.unitsPerTile) || projection.unitsPerTile <= 0) {
        throw ForgeError(ErrorKind::Operation, "UV projection requires axis 0–2 and positive units per tile");
    }
    for (const auto id : selection.ids) {
        auto& face = mesh.faces.at(id);
        face.projection.reset();
        for (auto& corner : face.corners) {
            const auto p = mesh.vertices.at(corner.vertex).position;
            const std::array axes{p.x, p.y, p.z};
            corner.uv = math::Vec2{axes[(projection.axis + 1) % 3] / projection.unitsPerTile,
                                  axes[(projection.axis + 2) % 3] / projection.unitsPerTile};
        }
    }
}

void unwrapUv(graphics::ModelDocument& document, const ModelSelection& selection) {
    auto& mesh = faceMesh(document, selection);
    std::set<Id> selected(selection.ids.begin(), selection.ids.end());
    std::map<Id, std::vector<Id>> neighbours;
    for (const auto id : selection.ids) {
        for (const auto& corner : mesh.faces.at(id).corners) {
            if (!mesh.edges.at(corner.edge).seam) {
                neighbours[corner.edge].push_back(id);
            }
        }
    }
    std::vector<Id> visited{selection.ids.front()};
    selected.erase(visited.front());
    for (std::size_t i = 0; i < visited.size(); ++i) {
        for (const auto& corner : mesh.faces.at(visited[i]).corners) {
            for (const auto adjacent : neighbours[corner.edge]) {
                if (selected.erase(adjacent)) {
                    visited.push_back(adjacent);
                }
            }
        }
    }
    if (!selected.empty()) {
        throw ForgeError(ErrorKind::Operation, "Planar unwrap requires a connected selection without interior seams");
    }

    const auto& first = mesh.faces.at(visited.front());
    const auto triangle = graphics::triangulateFace(mesh, first).front();
    const auto position = [&](const auto& face, std::size_t corner) {
        return mesh.vertices.at(face.corners[corner].vertex).position;
    };
    const auto origin = position(first, triangle[0]);
    const auto u = (position(first, triangle[1]) - origin).normalized();
    const auto n = u.cross(position(first, triangle[2]) - origin).normalized();
    const auto v = n.cross(u);
    float minU = std::numeric_limits<float>::infinity(), minV = minU;
    float maxU = -minU, maxV = -minU;
    float extent = 0;
    float distance = 0;
    std::map<Id, math::Vec2> coordinates;
    for (const auto id : visited) {
        const auto& face = mesh.faces.at(id);
        graphics::triangulateFace(mesh, face);
        for (const auto& corner : face.corners) {
            const auto offset = mesh.vertices.at(corner.vertex).position - origin;
            const math::Vec2 uv{offset.dot(u), offset.dot(v)};
            coordinates.emplace(corner.vertex, uv);
            minU = std::min(minU, uv.x);
            minV = std::min(minV, uv.y);
            maxU = std::max(maxU, uv.x);
            maxV = std::max(maxV, uv.y);
            extent = std::max(extent, offset.length());
            distance = std::max(distance, std::abs(offset.dot(n)));
        }
    }
    const auto size = std::max(maxU - minU, maxV - minV);
    if (!(size > 0 && std::isfinite(size) && distance <= extent * 1e-5f)) {
        throw ForgeError(ErrorKind::Operation, "Planar unwrap requires coplanar, nondegenerate faces");
    }
    for (const auto id : visited) {
        auto& face = mesh.faces.at(id);
        face.projection.reset();
        for (auto& corner : face.corners) {
            const auto uv = coordinates.at(corner.vertex);
            corner.uv = math::Vec2{(uv.x - minU) / size, (uv.y - minV) / size};
        }
    }
}

}
