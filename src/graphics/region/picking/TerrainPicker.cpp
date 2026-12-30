#include "TerrainPicker.h"

#include <cmath>
#include <cstddef>

#include "render/scene/SceneRay.h"

namespace eld::graphics {
namespace {

using eld::math::Vec3;

eld::world::TilePosition tileContaining(
    const Vec3& scenePosition,
    const eld::world::TerrainOrigin& sceneOrigin,
    int plane
) {
    return {
        sceneOrigin.x + static_cast<int>(std::floor(scenePosition.x)),
        sceneOrigin.y + static_cast<int>(std::floor(-scenePosition.z)),
        plane,
    };
}

} // namespace

std::optional<eld::world::TilePosition> TerrainPicker::pick(
    std::span<const TerrainPickSurface> surfaces,
    const eld::render::Camera& camera, eld::render::Viewport viewport,
    const eld::world::TerrainOrigin& sceneOrigin,
    float mouseX,
    float mouseY
) const {
    const auto hit = pickLayer(surfaces, camera, viewport, sceneOrigin, mouseX, mouseY);
    return hit ? std::optional{hit->tile} : std::nullopt;
}

std::optional<TerrainHit> TerrainPicker::pickLayer(
    std::span<const TerrainPickSurface> surfaces,
    const eld::render::Camera& camera, eld::render::Viewport viewport,
    const eld::world::TerrainOrigin& sceneOrigin,
    float mouseX,
    float mouseY
) const {
    const auto ray = eld::render::makeSceneRay(camera, viewport, mouseX, mouseY);
    if (!ray) {
        return std::nullopt;
    }

    std::optional<TerrainHit> target;
    float nearestDepth = camera.farPlane;
    for (const auto& surface : surfaces) {
        const eld::render::SceneRay localRay{ray->origin - surface.sceneOffset, ray->direction};
        if (surface.model.bounds && !eld::render::intersectsBounds(localRay, *surface.model.bounds,
                camera.nearPlane, nearestDepth)) {
            continue;
        }
        for (std::size_t meshIndex = 0; meshIndex < surface.model.meshes.size(); ++meshIndex) {
            const auto& mesh = surface.model.meshes[meshIndex];
            for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                const auto& a = mesh.vertices[mesh.indices[i]].position;
                const auto& b = mesh.vertices[mesh.indices[i + 1]].position;
                const auto& c = mesh.vertices[mesh.indices[i + 2]].position;
                const auto hit = eld::render::intersectTriangle(localRay, a, b, c);
                if (!hit || hit->depth < camera.nearPlane || hit->depth > nearestDepth
                    || (target && hit->depth == nearestDepth)) {
                    continue;
                }

                const auto point = ray->origin + ray->direction * hit->depth;
                const auto tile = tileContaining(point, sceneOrigin, surface.effectivePlane);
                // TerrainBuilder's triangles lie within a single tile. At a seam,
                // use the half-open tile that contains the hit and require its mesh.
                const Vec3 interior = (a + b + c) * (1.0f / 3.0f) + surface.sceneOffset;
                if (tile != tileContaining(interior, sceneOrigin, surface.effectivePlane)) {
                    continue;
                }

                const int layer = meshIndex < surface.meshSourcePlanes.size()
                    ? surface.meshSourcePlanes[meshIndex] : surface.effectivePlane;
                target = TerrainHit{tile, layer,
                    {sceneOrigin.x + point.x, sceneOrigin.y - point.z, point.y}};
                nearestDepth = hit->depth;
            }
        }
    }
    return target;
}

}
