#pragma once

#include <memory>

#include "render/model/RenderModel.h"
#include "Transform.h"

namespace eld::render {

struct RenderObject {
    std::shared_ptr<const RenderModel> model;
    Transform transform;
    bool visible = true;
    bool overlay = false;
};

}
