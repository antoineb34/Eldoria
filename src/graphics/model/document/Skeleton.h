#pragma once

#include <string>
#include <vector>

#include "math/Mat4.h"
#include "model/document/Types.h"

namespace eld::graphics::model {

struct Joint {
    Id id;
    Id node;
    std::string name;
    math::Mat4 inverseBind = math::Mat4::identity();
};

struct Skeleton {
    Id id;
    std::string name;
    std::vector<Joint> joints;
};

struct VertexWeight {
    Id vertex;
    Id joint;
    double weight;
};

struct Skin {
    Id id;
    Id mesh;
    Id skeleton;
    std::vector<VertexWeight> weights;
};

}
