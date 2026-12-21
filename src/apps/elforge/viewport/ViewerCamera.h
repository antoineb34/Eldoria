#pragma once

#include <algorithm>
#include <cmath>

#include "explorer/CacheExplorerState.h"
#include "render/scene/Pose.h"
#include "render/scene/Transform.h"

namespace eld::elforge::viewer {

inline void resetCamera(CacheExplorerState& state) {
    state.viewerAutoOrbit = false;
    state.viewportCameraPivot = {};
    state.viewportCameraDistance = 650.f;
    state.camera.rotation = {.42f, -.55f, 0.f};
    const auto pitch = state.camera.rotation.x;
    const auto yaw = state.camera.rotation.y;
    const eld::math::Vec3 forward{
        std::cos(pitch)*std::sin(yaw),
        -std::sin(pitch),
        std::cos(pitch)*std::cos(yaw)};
    state.camera.position = state.viewportCameraPivot - forward * state.viewportCameraDistance;
}

inline bool focusAsset(CacheExplorerState& state) {
    if (!state.activeRenderModel)
        return false;

    const auto& model = *state.activeRenderModel;

    const auto matrix =
        eld::render::buildModelMatrix(
            state.modelTransform);

    eld::math::Vec3 minimum{};
    eld::math::Vec3 maximum{};
    bool initialized = false;

    const auto include = [&](const auto& vertices) {
        for (const auto& vertex : vertices) {
            const auto p =
                matrix.transformPoint(vertex.position);

            if (!std::isfinite(p.x) ||
                !std::isfinite(p.y) ||
                !std::isfinite(p.z))
                continue;

            if (!initialized) {
                minimum = maximum = p;
                initialized = true;
                continue;
            }

            minimum.x = std::min(minimum.x,p.x);
            minimum.y = std::min(minimum.y,p.y);
            minimum.z = std::min(minimum.z,p.z);

            maximum.x = std::max(maximum.x,p.x);
            maximum.y = std::max(maximum.y,p.y);
            maximum.z = std::max(maximum.z,p.z);
        }
    };

    for (std::size_t i = 0;
         i < model.meshes.size(); ++i) {

        const auto& mesh = model.meshes[i];

        if (state.activePose &&
            i < state.activePose->meshes().size()) {

            const auto posed =
                eld::render::deformVertices(
                    mesh,state.activePose->meshes()[i]);

            include(posed);
        } else {
            include(mesh.vertices);
        }
    }

    if (!initialized)
        return false;

    const auto center =
        (minimum + maximum) * .5f;

    const auto extent =
        (maximum - minimum) * .5f;

    const float radius = std::max(
        1.f,std::sqrt(
            extent.x*extent.x +
            extent.y*extent.y +
            extent.z*extent.z));

    const float aspect =
        float(std::max(1,state.viewportWidth)) /
        float(std::max(1,state.viewportHeight));

    const float vertical =
        std::clamp(
            state.camera.verticalFov*.5f,
            .05f,1.5f);

    const float horizontal =
        std::atan(std::tan(vertical)*aspect);

    const float limitingAngle =
        std::min(vertical,horizontal);

    const float distance = std::max(
        radius / std::sin(limitingAngle) * 1.15f,
        radius + state.camera.nearPlane * 2.f);

    const float pitch = state.camera.rotation.x;
    const float yaw = state.camera.rotation.y;

    const eld::math::Vec3 forward{
        std::cos(pitch)*std::sin(yaw),
        -std::sin(pitch),
        std::cos(pitch)*std::cos(yaw)
    };

    state.viewerAutoOrbit = false;
    state.viewportCameraPivot = center;
    state.viewportCameraDistance = distance;

    state.camera.position =
        center - forward * distance;

    return true;
}

} // namespace eld::elforge::viewer
