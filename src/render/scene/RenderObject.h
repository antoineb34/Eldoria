#pragma once

#include <memory>

#include "render/model/Model.h"
#include "Transform.h"

namespace eld::render {

struct RenderObject {
    std::shared_ptr<const Model> model;
    Transform transform;
    bool visible = true;
    bool overlay = false;
};

}
