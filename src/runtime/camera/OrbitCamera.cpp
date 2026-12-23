#include "OrbitCamera.h"

#include "host/input/InputState.h"
#include "render/camera/Camera.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace eld::runtime
{
    void OrbitCamera::setTarget(const math::Vec3& target)
    {
        target_ = target;
    }

    void OrbitCamera::update(
        render::Camera& camera,
        const host::InputState& input,
        float deltaTime)
    {
        constexpr float rotationSpeed = 1.5f;
        constexpr float zoomSpeed = 1.5f;

        const float rotation =
            rotationSpeed * std::clamp(deltaTime, 0.0f, 0.1f);

        if (input.key(SDL_SCANCODE_LEFT).down)
        {
            yaw_ += rotation;
        }

        if (input.key(SDL_SCANCODE_RIGHT).down)
        {
            yaw_ -= rotation;
        }

        if (input.key(SDL_SCANCODE_UP).down)
        {
            pitch_ += rotation;
        }

        if (input.key(SDL_SCANCODE_DOWN).down)
        {
            pitch_ -= rotation;
        }

        yaw_ = std::remainder(
            yaw_, 2.0f * std::numbers::pi_v<float>);

        pitch_ = std::clamp(pitch_, 0.15f, 1.35f);

        distance_ = std::clamp(
            distance_ - input.wheelY * zoomSpeed,
            4.0f,
            30.0f
        );

        const float horizontalDistance =
            std::cos(pitch_) * distance_;

        camera.position = {
            target_.x + std::sin(yaw_) * horizontalDistance,
            target_.y + std::sin(pitch_) * distance_,
            target_.z + std::cos(yaw_) * horizontalDistance
        };

        camera.rotation = {
            -pitch_,
            yaw_,
            0.0f
        };
    }
}
