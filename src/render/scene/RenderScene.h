#pragma once

#include <optional>
#include <vector>

#include "camera/Camera.h"
#include "Environment.h"
#include "RenderObject.h"

namespace eld::render {

struct RenderScene {
    Camera camera;
    std::vector<RenderObject> objects;
    std::optional<Environment> environment;
};

}
