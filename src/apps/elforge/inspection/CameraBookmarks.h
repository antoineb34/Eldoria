#pragma once

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <nlohmann/json.hpp>
#include "capture/SceneCapture.h"
#include "render/camera/CameraView.h"

namespace eld::elforge::bookmarks {

inline nlohmann::json perspective(const render::Camera& camera, unsigned width, unsigned height) {
    const auto scale = 2048.f/std::max({2048u,width,height});
    return {{"width",std::max(1u,unsigned(std::round(scale*width)))},
            {"height",std::max(1u,unsigned(std::round(scale*height)))},
            {"near",camera.nearPlane},{"far",camera.farPlane},{"vertical_fov_radians",camera.verticalFov}};
}

// The map preview is +Z north with positive pitch down. The world renderer
// looks along -Z, with +Z south. Preserve the actual pan and focus elevation.
inline nlohmann::json map(const render::Camera& camera, unsigned width, unsigned height,
                          unsigned region, unsigned plane, math::Vec3 offset, float ground,
                          float yaw, float pitch, float distance) {
    auto result = perspective(camera,width,height);
    result.update({{"style","lit_world"},{"view","orbit"},{"region",region},{"plane",plane},
                   {"orbit_yaw",std::numbers::pi_v<float>-yaw},{"orbit_pitch",pitch},{"distance",distance},
                   {"focus",{offset.x,ground+offset.y,-offset.z}}});
    return result;
}

struct MapPose {
    math::Vec3 offset;
    float yaw, pitch, distance;
};

// Accept both an editor orbit and a playtest inspect.capture_camera. Recover
// the pivot from the actual camera direction to avoid a jump on the next pan.
inline MapPose mapPose(const forge::CaptureRequest& request, const render::Camera& camera, float ground) {
    if (request.style!=forge::CaptureStyle::LitWorld ||
        (request.view!=forge::CaptureView::Explicit && (request.view!=forge::CaptureView::Orbit || !request.focus)) ||
        !request.distance || !std::isfinite(*request.distance) ||
        *request.distance<=camera.nearPlane || *request.distance>=camera.farPlane ||
        camera.rotation.x>0 || camera.rotation.x < -std::numbers::pi_v<float>/2)
        throw std::runtime_error("Choose an orbit or player camera from this map region.");
    const auto pivot = camera.position + render::buildCameraView(camera).forward * *request.distance;
    return {{pivot.x,pivot.y-ground,-pivot.z},std::numbers::pi_v<float> - camera.rotation.y,
            -camera.rotation.x,*request.distance};
}

inline nlohmann::json model(const render::Camera& camera, unsigned width, unsigned height, float distance) {
    const auto p = camera.position, r = camera.rotation;
    auto result = perspective(camera,width,height);
    result.update({{"style","gl_preview"},{"view","explicit"},{"position",{p.x,p.y,p.z}},
                   {"rotation_radians",{r.x,r.y,r.z}},{"distance",distance}});
    return result;
}

}
