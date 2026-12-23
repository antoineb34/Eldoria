#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include "model/ModelCommand.h"
#include "render/camera/Projection.h"
#include "render/picking/ScenePicker.h"
#include "render/scene/Pose.h"

namespace eld::forge {

// Project the source polygon identified by the nearest visible triangle. The
// same screen coordinates drive agent picks, hover feedback and click selection.
struct ProjectedModelFace {
    using Point = render::ScreenPoint;
    GeometryId mesh, face;
    std::map<GeometryId,Point> vertices;
    std::map<GeometryId,std::pair<GeometryId,GeometryId>> edges;
    std::vector<std::array<GeometryId,3>> triangles;

    std::optional<GeometryId> pick(ElementKind kind, float x, float y, float radius = 12.f) const {
        if (kind == ElementKind::Face) return face;
        std::optional<GeometryId> result;
        const auto consider = [&](GeometryId id, float px, float py) {
            const float distance = std::hypot(x-px,y-py);
            if (distance < radius) { radius=distance; result=id; }
        };
        if (kind == ElementKind::Vertex) {
            for (const auto& [id,point] : vertices) consider(id,point.x,point.y);
        } else {
            for (const auto& [id,ends] : edges) {
                const auto a = vertices.at(ends.first), b = vertices.at(ends.second);
                const float dx = b.x-a.x, dy = b.y-a.y, length = dx*dx+dy*dy;
                if (length < .001f) continue;
                const float t = std::clamp(((x-a.x)*dx+(y-a.y)*dy)/length,0.f,1.f);
                consider(id,a.x+t*dx,a.y+t*dy);
            }
        }
        return result;
    }
};

inline std::optional<ProjectedModelFace> projectModelFace(
        const render::RenderScene& scene, const render::ScenePickHit& hit) {
    if (hit.objectIndex >= scene.objects.size()) return std::nullopt;
    const auto& object = scene.objects[hit.objectIndex];
    if (!object.model || hit.meshIndex >= object.model->meshes.size()) return std::nullopt;
    const auto& mesh = object.model->meshes[hit.meshIndex];
    if (!mesh.sourceMeshId || hit.firstIndex/3 >= mesh.sourceFaceIds.size() ||
        mesh.sourceVertexIds.size() != mesh.vertices.size()) return std::nullopt;
    ProjectedModelFace polygon{*mesh.sourceMeshId,mesh.sourceFaceIds[hit.firstIndex/3],{},{},{}};
    const auto posed = object.pose ? render::deformVertices(mesh,object.pose->meshes().at(hit.meshIndex))
                                    : std::vector<render::RenderVertex>{};
    const auto& vertices = object.pose ? posed : mesh.vertices;
    const auto transform = render::buildModelMatrix(object.transform);
    const auto view = render::buildViewMatrix(scene.camera);
    const auto projection = render::buildProjectionMatrix(scene.camera);
    std::map<std::pair<GeometryId,GeometryId>,unsigned> incidence;
    for (std::size_t t=0; t<mesh.sourceFaceIds.size() && t*3+2<mesh.indices.size(); ++t) {
        if (mesh.sourceFaceIds[t] != polygon.face) continue;
        std::array<GeometryId,3> ids;
        for (std::size_t k=0; k<3; ++k) {
            const auto index = mesh.indices[3*t+k];
            if (index >= vertices.size()) return std::nullopt;
            ids[k] = mesh.sourceVertexIds[index];
            if (polygon.vertices.contains(ids[k])) continue;
            const auto p = render::projectPoint(transform.transformPoint(vertices[index].position),view,projection,scene.camera);
            if (p.depth >= scene.camera.nearPlane && p.depth <= scene.camera.farPlane &&
                std::isfinite(p.x) && std::isfinite(p.y)) polygon.vertices.emplace(ids[k],p);
        }
        for (std::size_t k=0; k<3; ++k) ++incidence[std::minmax(ids[k],ids[(k+1)%3])];
        if (std::ranges::all_of(ids,[&](auto id){return polygon.vertices.contains(id);}))
            polygon.triangles.push_back(ids);
    }
    // An internal triangulation diagonal is never an editable edge, even
    // when an unrelated face happens to connect the same two vertices.
    for (const auto& edge : mesh.sourceEdges) {
        if (!polygon.vertices.contains(edge.a) || !polygon.vertices.contains(edge.b)) continue;
        const auto it = incidence.find(std::minmax(edge.a,edge.b));
        if (it != incidence.end() && it->second == 1)
            polygon.edges.emplace(edge.id,std::pair{edge.a,edge.b});
    }
    return polygon;
}

inline std::optional<GeometryId> pickModelElement(const render::RenderScene& scene,
        const render::ScenePickHit& hit, ElementKind kind, float x, float y, float radius = 12.f) {
    const auto polygon = projectModelFace(scene,hit);
    return polygon ? polygon->pick(kind,x,y,radius) : std::nullopt;
}

}
