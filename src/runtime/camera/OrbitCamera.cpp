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
        constexpr float wheelStepsToDouble = 6.0f;
        constexpr float radiansPerPixel = 0.005f;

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

        // Mouse motion is already a displacement. Ignore movement before the press.
        const auto& middle = input.mouseButton(host::MouseButton::Middle);
        if (middle.down && !middle.pressed)
        {
            yaw_ -= input.mouseDeltaX * radiansPerPixel;
            pitch_ -= input.mouseDeltaY * radiansPerPixel;
        }

        yaw_ = std::remainder(
            yaw_, 2.0f * std::numbers::pi_v<float>);

        pitch_ = std::clamp(pitch_, 0.15f, 1.35f);

        // Equal wheel steps change the distance by the same ratio at every scale.
        const float next = distance_ * std::exp2(-input.wheelY / wheelStepsToDouble);

        // Keep the target inside the view volume as the camera approaches or recedes.
        constexpr render::Camera defaults{};
        const float nearPlane = std::min(next * 0.05f, defaults.nearPlane);
        const float farPlane = std::max(next * 2.0f, defaults.farPlane);

        // Ignore only steps that would invalidate the floating-point projection.
        if (std::isnormal(nearPlane) && std::isfinite(2.0f * farPlane * nearPlane))
        {
            distance_ = next;
            camera.nearPlane = nearPlane;
            camera.farPlane = farPlane;
        }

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
