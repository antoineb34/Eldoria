#pragma once

#include <optional>
#include <vector>

#include "math/Vec4.h"
#include "camera/Camera.h"
#include "Environment.h"
#include "render/scene/Object.h"

namespace eld::render {

struct Scene {
    Camera camera;
    std::vector<Object> objects;
    std::optional<Environment> environment;
    math::Vec4 clearColor{};
};

}
