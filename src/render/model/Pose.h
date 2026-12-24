#pragma once

#include <memory>
#include <span>
#include <vector>

#include "math/Mat4.h"
#include "render/model/Model.h"

namespace eld::render {

// Matrices map immutable render-model vertices into posed render-model space.
struct MeshPose {
    eld::math::Mat4 rigid = eld::math::Mat4::identity();
    std::vector<eld::math::Mat4> palette;
};

class Pose {
public:
    static std::shared_ptr<const Pose> create(
        const std::shared_ptr<const Model>& model, std::vector<MeshPose> meshes);

    void requireModel(const std::shared_ptr<const Model>& model) const;
    const std::vector<MeshPose>& meshes() const { return meshes_; }
    const std::optional<ModelBounds>& bounds() const { return bounds_; }

private:
    Pose(const std::shared_ptr<const Model>& model, std::vector<MeshPose> meshes,
         std::optional<ModelBounds> bounds);

    std::weak_ptr<const Model> model_;
    std::vector<MeshPose> meshes_;
    std::optional<ModelBounds> bounds_;
};

std::vector<Vertex> deformVertices(const Mesh& mesh, const MeshPose& pose);
std::shared_ptr<const Model> deformModel(const std::shared_ptr<const Model>& model, const Pose& pose);

}
