#include "TerrainPicker.h"

#include <cmath>
#include <cstddef>

#include "render/camera/LitWorldCamera.h"

namespace eld::graphics {
namespace {

using eld::math::Vec3;

std::optional<float> intersectTriangle(
    const Vec3& origin,
    const Vec3& direction,
    const Vec3& a,
    const Vec3& b,
    const Vec3& c
) {
    // Möller–Trumbore intersection for the two-sided terrain mesh.
    constexpr float epsilon = 0.000001f;
    const Vec3 edge1 = b - a;
    const Vec3 edge2 = c - a;
    const Vec3 perpendicular = direction.cross(edge2);
    const float determinant = edge1.dot(perpendicular);
    if (std::abs(determinant) < epsilon) {
        return std::nullopt;
    }

    const Vec3 offset = origin - a;
    const float u = offset.dot(perpendicular) / determinant;
    const Vec3 cross = offset.cross(edge1);
    const float v = direction.dot(cross) / determinant;
    if (u < -epsilon || v < -epsilon || u + v > 1.0f + epsilon) {
        return std::nullopt;
    }
    return edge2.dot(cross) / determinant;
}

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
    const eld::render::Camera& camera,
    const eld::world::TerrainOrigin& sceneOrigin,
    float mouseX,
    float mouseY
) const {
    const float width = static_cast<float>(camera.viewportWidth);
    const float height = static_cast<float>(camera.viewportHeight);
    if (!(mouseX >= 0.0f && mouseX < width && mouseY >= 0.0f && mouseY < height)) {
        return std::nullopt;
    }

    const auto view = eld::render::opengl::buildLitWorldCamera(camera);
    const float ndcX = 2.0f * mouseX / width - 1.0f;
    const float ndcY = 1.0f - 2.0f * mouseY / height;
    // The unnormalized ray advances one unit of forward depth per unit of t.
    const Vec3 direction = view.forward
        + view.right * (ndcX / view.horizontalProjectionScale)
        + view.up * (ndcY / view.verticalProjectionScale);

    std::optional<eld::world::TilePosition> target;
    float nearestDepth = camera.farPlane;
    for (const auto& surface : surfaces) {
        const Vec3 localOrigin = camera.position - surface.sceneOffset;
        for (const auto& mesh : surface.model.meshes) {
            for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                const auto& a = mesh.vertices[mesh.indices[i]].position;
                const auto& b = mesh.vertices[mesh.indices[i + 1]].position;
                const auto& c = mesh.vertices[mesh.indices[i + 2]].position;
                const auto depth = intersectTriangle(localOrigin, direction, a, b, c);
                if (!depth || *depth < camera.nearPlane || *depth > nearestDepth
                    || (target && *depth == nearestDepth)) {
                    continue;
                }

                const auto tile = tileContaining(
                    camera.position + direction * *depth, sceneOrigin, surface.effectivePlane);
                // TerrainBuilder's triangles lie within a single tile. At a seam,
                // use the half-open tile that contains the hit and require its mesh.
                const Vec3 interior = (a + b + c) * (1.0f / 3.0f) + surface.sceneOffset;
                if (tile != tileContaining(interior, sceneOrigin, surface.effectivePlane)) {
                    continue;
                }

                target = tile;
                nearestDepth = *depth;
            }
        }
    }
    return target;
}

}
