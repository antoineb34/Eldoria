#pragma once

#include "render/model/ModelHandle.h"
#include "Transform.h"

namespace eld::render {

struct RenderObject {
    ModelHandle model;
    Transform transform;
    bool visible = true;
    bool overlay = false;
};

}
