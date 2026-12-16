#include "render/model/Pose.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace eld::render {
namespace {

using eld::math::Mat4;
using eld::math::Vec3;

bool finite(Vec3 value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

bool affine(const Mat4& matrix) {
    for (const auto& row : matrix.m) {
        if (!std::ranges::all_of(row, [](float value) { return std::isfinite(value); })) {
            return false;
        }
    }
    return matrix.m[0][3] == 0 && matrix.m[1][3] == 0 &&
           matrix.m[2][3] == 0 && matrix.m[3][3] == 1;
}

void include(std::optional<ModelBounds>& bounds, Vec3 point) {
    if (!finite(point)) {
        throw std::invalid_argument("Pose bounds exceed the finite render coordinate range");
    }
    if (!bounds) {
        bounds = ModelBounds{point, point};
        return;
    }
    auto& [low, high] = *bounds;
    low = {std::min(low.x, point.x), std::min(low.y, point.y), std::min(low.z, point.z)};
    high = {std::max(high.x, point.x), std::max(high.y, point.y), std::max(high.z, point.z)};
}

void include(std::optional<ModelBounds>& result, const ModelBounds& source, const Mat4& matrix) {
    for (const auto x : {source.minimum.x, source.maximum.x}) {
        for (const auto y : {source.minimum.y, source.maximum.y}) {
            for (const auto z : {source.minimum.z, source.maximum.z}) {
                include(result, matrix.transformPoint({x, y, z}));
            }
        }
    }
}

Mat4 blended(const SkinInfluences& influences, const MeshPose& pose) {
    Mat4 matrix{};
    float total = 0;
    for (std::size_t index = 0; index < influences.weights.size(); ++index) {
        const auto weight = influences.weights[index];
        if (weight == 0) {
            continue;
        }
        const auto& joint = pose.palette.at(influences.joints[index]);
        for (std::size_t row = 0; row < 4; ++row) {
            for (std::size_t col = 0; col < 3; ++col) {
                matrix.m[row][col] += joint.m[row][col] * weight;
            }
        }
        total += weight;
    }
    if (total == 0) {
        return pose.rigid;
    }
    for (auto& row : matrix.m) {
        for (std::size_t col = 0; col < 3; ++col) {
            row[col] /= total;
        }
    }
    matrix.m[3][3] = 1;
    return matrix;
}

Vec3 normal(Vec3 value, const Mat4& matrix) {
    const Vec3 x{matrix.m[0][0], matrix.m[0][1], matrix.m[0][2]};
    const Vec3 y{matrix.m[1][0], matrix.m[1][1], matrix.m[1][2]};
    const Vec3 z{matrix.m[2][0], matrix.m[2][1], matrix.m[2][2]};
    const auto a = y.cross(z);
    const auto determinant = x.dot(a);
    const auto transformed = a * value.x + z.cross(x) * value.y + x.cross(y) * value.z;
    const auto length = transformed.length();
    return std::isfinite(length) && length > 0 && std::isfinite(determinant) && determinant != 0
        ? transformed * ((determinant < 0 ? -1.0f : 1.0f) / length)
        : value;
}

}

Pose::Pose(const std::shared_ptr<const RenderModel>& model, std::vector<MeshPose> meshes,
           std::optional<ModelBounds> bounds)
    : model_(model), meshes_(std::move(meshes)), bounds_(bounds) {}

std::shared_ptr<const Pose> Pose::create(const std::shared_ptr<const RenderModel>& model,
                                         std::vector<MeshPose> poses) {
    if (!model || poses.size() != model->meshes.size()) {
        throw std::invalid_argument("Pose must supply one binding for every model mesh");
    }
    std::optional<ModelBounds> bounds;
    bool finiteBounds = true;
    for (std::size_t index = 0; index < poses.size(); ++index) {
        const auto& mesh = model->meshes[index];
        const auto& pose = poses[index];
        if (pose.palette.size() != mesh.jointCount || !affine(pose.rigid) ||
            !std::ranges::all_of(pose.palette, affine)) {
            throw std::invalid_argument("Pose palette or rigid transform is incompatible with its mesh");
        }
        if (!mesh.bounds) {
            finiteBounds &= mesh.vertices.empty();
            continue;
        }
        include(bounds, *mesh.bounds, pose.rigid);
        // Every weighted position is a convex combination of these transformed bounds.
        for (const auto& joint : pose.palette) {
            include(bounds, *mesh.bounds, joint);
        }
    }
    return std::shared_ptr<const Pose>(new Pose(model, std::move(poses), finiteBounds ? bounds : std::nullopt));
}

void Pose::requireModel(const std::shared_ptr<const RenderModel>& model) const {
    if (!model || model_.owner_before(model) || model.owner_before(model_) || model_.lock().get() != model.get()) {
        throw std::invalid_argument("Pose was built for a different render model");
    }
}

std::vector<RenderVertex> deformVertices(const RenderMesh& mesh, const MeshPose& pose) {
    if (pose.palette.size() != mesh.jointCount ||
        (!mesh.influences.empty() && mesh.influences.size() != mesh.vertices.size())) {
        throw std::invalid_argument("Cannot deform a mesh with a mismatched pose palette or skin binding");
    }
    auto result = mesh.vertices;
    for (std::size_t index = 0; index < result.size(); ++index) {
        const auto matrix = mesh.influences.empty() ? pose.rigid : blended(mesh.influences[index], pose);
        auto& vertex = result[index];
        vertex.position = matrix.transformPoint(vertex.position);
        vertex.normal = normal(vertex.normal, matrix);
    }
    return result;
}

std::shared_ptr<const RenderModel> deformModel(const std::shared_ptr<const RenderModel>& model, const Pose& pose) {
    pose.requireModel(model);
    RenderModel output;
    output.materials = model->materials;
    for (std::size_t index = 0; index < model->meshes.size(); ++index) {
        const auto& mesh = model->meshes[index];
        output.meshes.push_back({deformVertices(mesh, pose.meshes()[index]), mesh.indices, mesh.sections});
    }
    return RenderModel::create(std::move(output));
}

}
