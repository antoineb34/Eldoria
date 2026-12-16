#pragma once

#include <array>

#include "math/Mat4.h"

namespace eld::graphics {

inline double determinant(const math::Mat4& matrix) {
    const auto& m = matrix.m;
    return double(m[0][0]) * (double(m[1][1]) * m[2][2] - double(m[2][1]) * m[1][2]) -
           double(m[1][0]) * (double(m[0][1]) * m[2][2] - double(m[2][1]) * m[0][2]) +
           double(m[2][0]) * (double(m[0][1]) * m[1][2] - double(m[1][1]) * m[0][2]);
}

inline std::array<double, 3> transformed(const math::Mat4& matrix, math::Vec3 p) {
    std::array<double, 3> result{};
    for (unsigned axis = 0; axis < 3; ++axis) {
        result[axis] = double(matrix.m[0][axis]) * p.x + double(matrix.m[1][axis]) * p.y +
                       double(matrix.m[2][axis]) * p.z + double(matrix.m[3][axis]);
    }
    return result;
}

inline math::Vec3 transformedNormal(const math::Mat4& transform, math::Vec3 normal) {
    const auto& m = transform.m;
    const math::Vec3 x{m[0][0], m[0][1], m[0][2]}, y{m[1][0], m[1][1], m[1][2]}, z{m[2][0], m[2][1], m[2][2]};
    const auto transformed = y.cross(z) * normal.x + z.cross(x) * normal.y + x.cross(y) * normal.z;
    return (transformed * (determinant(transform) < 0 ? -1.0f : 1.0f)).normalized();
}

}
