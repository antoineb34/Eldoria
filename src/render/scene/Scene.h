#pragma once

#include <optional>
#include <vector>

#include "Environment.h"
#include "render/scene/Object.h"

namespace eld::render {

struct Scene {
    std::vector<Object> objects;
    std::optional<Environment> environment;
};

}
