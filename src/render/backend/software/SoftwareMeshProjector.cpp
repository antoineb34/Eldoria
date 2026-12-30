#include "SoftwareMeshProjector.h"

#include <cmath>

#include "camera/CameraView.h"
#include "math/Mat4.h"

namespace eld::render {

namespace {

math::Mat4 worldViewMatrix(const Camera& camera, Viewport viewport) {
    // Use the runtime's camera axes with positive depth for CPU projection.
    const auto view = buildCameraView(camera, viewport);
    const auto& r = view.right;
    const auto& u = view.up;
    const auto& f = view.forward;
    const auto& p = camera.position;
    return {{
        {r.x, u.x, f.x, 0.0f},
        {r.y, u.y, f.y, 0.0f},
        {r.z, u.z, f.z, 0.0f},
        {-p.dot(r), -p.dot(u), -p.dot(f), 1.0f}
    }};
}

bool isVisible(
    const ScreenPoint& point,
    const Camera& camera
) {
    return
        std::isfinite(point.x) &&
        std::isfinite(point.y) &&
        std::isfinite(point.depth) &&
        point.depth >= camera.nearPlane &&
        point.depth <= camera.farPlane;
}

}

SoftwareProjectedMesh SoftwareMeshProjector::project(
    std::span<const Vertex> vertices,
    const Transform& transform,
    const Camera& camera, Viewport viewport,
    View view
) const {
    SoftwareProjectedMesh result;

    const eld::math::Mat4 modelMatrix =
        buildModelMatrix(
            transform
        );

    const auto viewMatrix = view == View::World
        ? worldViewMatrix(camera, viewport)
        : buildViewMatrix(camera);

    const eld::math::Mat4 projectionMatrix =
        buildProjectionMatrix(
            camera, viewport
        );

    result.vertices.reserve(
        vertices.size()
    );

    for (
        const eld::render::Vertex& vertex :
        vertices
    ) {
        const eld::math::Vec3 worldPosition =
            modelMatrix.transformPoint(
                vertex.position
            );

        const ScreenPoint screen =
            projectPoint(
                worldPosition,
                viewMatrix,
                projectionMatrix,
                viewport
            );

        result.vertices.push_back({
            screen,
            vertex.uv,
            vertex.color,
            isVisible(screen, camera)
        });
    }

    return result;
}

}
