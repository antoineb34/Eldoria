#pragma once

#include <algorithm>
#include <cmath>
#include <optional>

#include "render/camera/Camera.h"
#include "render/camera/LitWorldCamera.h"
#include "render/model/ModelResource.h"

namespace eld::graphics {

struct SceneRay {
    eld::math::Vec3 origin;
    eld::math::Vec3 direction;
};

inline bool intersectsBounds(const SceneRay& ray, const eld::render::ModelBounds& bounds, float first, float last) {
    const auto overlapsAxis = [&first, &last](float origin, float direction, float min, float max) {
        // Expand the slab by a small relative tolerance for a ray on a mesh edge.
        const float margin = 0.000001f * std::max({1.0f, std::abs(min), std::abs(max)});
        min -= margin;
        max += margin;
        if (direction == 0.0f) {
            return origin >= min && origin <= max;
        }
        const float near = (min - origin) / direction;
        const float far = (max - origin) / direction;
        first = std::max(first, std::min(near, far));
        last = std::min(last, std::max(near, far));
        return first <= last;
    };
    return overlapsAxis(ray.origin.x, ray.direction.x, bounds.minimum.x, bounds.maximum.x)
        && overlapsAxis(ray.origin.y, ray.direction.y, bounds.minimum.y, bounds.maximum.y)
        && overlapsAxis(ray.origin.z, ray.direction.z, bounds.minimum.z, bounds.maximum.z);
}

struct TriangleIntersection {
    float depth;
    float u;
    float v;
};

inline std::optional<SceneRay> makeSceneRay(const eld::render::Camera& camera, float x, float y) {
    const float width = static_cast<float>(camera.viewportWidth);
    const float height = static_cast<float>(camera.viewportHeight);
    if (!(x >= 0.0f && x < width && y >= 0.0f && y < height)) {
        return std::nullopt;
    }

    const auto view = eld::render::opengl::buildLitWorldCamera(camera);
    const float ndcX = 2.0f * x / width - 1.0f;
    const float ndcY = 1.0f - 2.0f * y / height;
    // Leaving the ray unnormalized keeps its parameter in forward view-depth units.
    return SceneRay{camera.position, view.forward
        + view.right * (ndcX / view.horizontalProjectionScale)
        + view.up * (ndcY / view.verticalProjectionScale)};
}

inline std::optional<TriangleIntersection> intersectTriangle(
    const SceneRay& ray, const eld::math::Vec3& a, const eld::math::Vec3& b, const eld::math::Vec3& c
) {
    // Both the lit world and the terrain query accept either winding.
    constexpr float epsilon = 0.000001f;
    const auto edge1 = b - a;
    const auto edge2 = c - a;
    const auto perpendicular = ray.direction.cross(edge2);
    const float determinant = edge1.dot(perpendicular);
    if (std::abs(determinant) < epsilon) {
        return std::nullopt;
    }

    const auto offset = ray.origin - a;
    const float u = offset.dot(perpendicular) / determinant;
    const auto cross = offset.cross(edge1);
    const float v = ray.direction.dot(cross) / determinant;
    if (u < -epsilon || v < -epsilon || u + v > 1.0f + epsilon) {
        return std::nullopt;
    }
    return TriangleIntersection{edge2.dot(cross) / determinant, u, v};
}

}
