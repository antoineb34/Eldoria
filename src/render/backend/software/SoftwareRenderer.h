#pragma once

#include <span>

#include "Framebuffer.h"
#include "SoftwareMeshProjector.h"
#include "TriangleRasterizer.h"
#include "render/scene/RenderScene.h"

namespace eld::render {

class SoftwareRenderer {
public:
    // Optional per-object winding overrides for scenes with mixed conventions.
    enum class Winding { Default, Reversed };

    [[nodiscard]] Framebuffer render(
        const RenderScene& scene,
        ColorPixel clearColor = {},
        std::span<const Winding> winding = {}
    ) const;

private:
    void drawModel(
        Framebuffer& framebuffer,
        const RenderModel& model,
        const Pose* pose,
        const Transform& transform,
        const Camera& camera,
        Winding winding
    ) const;

    SoftwareMeshProjector projector_;
    TriangleRasterizer rasterizer_;
};

}
