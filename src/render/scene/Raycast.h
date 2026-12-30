#pragma once

#include <cstddef>
#include <optional>

#include "render/camera/Camera.h"
#include "render/camera/Viewport.h"
#include "math/Vec2.h"
#include "math/Vec3.h"
#include "render/scene/Scene.h"

namespace eld::render {

// Identifies geometry in this frame's submitted scene.
struct RaycastHit {
    std::size_t objectIndex;
    std::size_t meshIndex;
    std::size_t firstIndex;
    float depth; // Forward distance along the camera axis.
    eld::math::Vec3 position{}; // Scene coordinates, before any depth bias.
    float distance{}; // Euclidean distance from the camera.

    [[nodiscard]] std::size_t triangleIndex() const noexcept { return firstIndex / 3; }
};


enum class RaycastProjection {
    LitWorld,
    ModelPreview,
    // Match preview rasterization for surface inspection. Pixel centers are
    // (column + 0.5, row + 0.5). The two renderers differ on tied depths.
    SoftwarePreview,
    OpenGLPreview
};

// Coordinates are framebuffer pixels relative to the top-left of this scene's viewport.
// This query is also available to offline tools without a graphics context.
[[nodiscard]] std::optional<RaycastHit> raycast(
    const Scene& scene, const Camera& camera, Viewport viewport, float viewportX, float viewportY,
    RaycastProjection projection = RaycastProjection::LitWorld
);

[[nodiscard]] inline std::optional<RaycastHit> raycast(
    const Scene& scene, const Camera& camera, Viewport viewport, eld::math::Vec2 pixel,
    RaycastProjection projection = RaycastProjection::LitWorld
) {
    return raycast(scene, camera, viewport, pixel.x, pixel.y, projection);
}

}
