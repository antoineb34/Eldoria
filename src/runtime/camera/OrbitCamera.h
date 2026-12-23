#pragma once

#include "math/Vec3.h"

namespace eld::host
{
    struct InputState;
}

namespace eld::render
{
    struct Camera;
}

namespace eld::runtime
{
    class OrbitCamera
    {
    public:
        void setTarget(const math::Vec3& target);

        void update(
            render::Camera& camera,
            const host::InputState& input,
            float deltaTime
        );

    private:
        math::Vec3 target_{};

        float yaw_ = 0.0f;
        float pitch_ = 0.55f;
        float distance_ = 12.0f;
    };
}
