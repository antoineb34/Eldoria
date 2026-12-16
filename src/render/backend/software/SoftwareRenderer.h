#pragma once

#include "Framebuffer.h"
#include "SoftwareMeshProjector.h"
#include "TriangleRasterizer.h"
#include "render/scene/RenderScene.h"

namespace eld::render {

class SoftwareRenderer {
public:
    [[nodiscard]] Framebuffer render(
        const RenderScene& scene,
        ColorPixel clearColor = {}
    ) const;

private:
    void drawModel(
        Framebuffer& framebuffer,
        const RenderModel& model,
        const Pose* pose,
        const Transform& transform,
        const Camera& camera
    ) const;

    SoftwareMeshProjector projector_;
    TriangleRasterizer rasterizer_;
};

}
