#pragma once

#include <optional>
#include <string>

#include "math/Mat4.h"
#include "model/document/Types.h"

namespace eld::graphics::model {

struct Transform {
    math::Vec3 position{0, 0, 0};
    math::Vec4 rotation{0, 0, 0, 1};
    math::Vec3 scale{1, 1, 1};
    // A source may provide an affine basis that has no lossless TRS decomposition.
    std::optional<math::Mat4> affine;

    math::Mat4 matrix() const;
};

struct Node {
    Id id;
    std::string name;
    std::optional<Id> parent;
    Transform transform;
    std::optional<Id> mesh;
    std::optional<Id> skin;
};

}
