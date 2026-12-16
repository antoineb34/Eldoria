#pragma once

#include <set>

#include "model/ModelCommand.h"

namespace eld::forge {

class DeformSelection {
public:
    DeformSelection(graphics::model_document::Mesh& mesh, const std::set<graphics::ModelElementId>& vertices);

    void bend(std::uint8_t axis, math::Vec3 pivot, float curvature);
    void twist(std::uint8_t axis, math::Vec3 pivot, float radiansPerUnit);
    void taper(std::uint8_t axis, math::Vec3 pivot, float rate);
    void inflate(float distance);
    void smooth(float amount, std::uint8_t iterations);

private:
    graphics::model_document::Mesh& mesh_;
    const std::set<graphics::ModelElementId>& vertices_;
    std::set<graphics::ModelElementId> faces_;
    void check() const;
};

}
