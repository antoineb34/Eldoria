#pragma once

#include <span>

#include "Framebuffer.h"
#include "SoftwareMeshProjector.h"
#include "TriangleRasterizer.h"
#include "math/Vec4.h"
#include "render/pipeline/RenderPass.h"
#include "render/scene/Scene.h"

namespace eld::render {

class SoftwareRenderer {
public:
    void draw(const Scene& scene, const Camera& camera, Viewport viewport, math::Vec4 clearColor = {});
    [[nodiscard]] const Framebuffer& framebuffer() const { return framebuffer_; }

    // Optional per-object winding overrides for scenes with mixed conventions.
    enum class Winding { Default, Reversed };

    [[nodiscard]] Framebuffer render(
        const Scene& scene, const Camera& camera, Viewport viewport,
        ColorPixel clearColor = {},
        std::span<const Winding> winding = {}
    ) const;

private:
    using View = SoftwareMeshProjector::View;

    void renderInto(
        Framebuffer& framebuffer,
        const Scene& scene, const Camera& camera, Viewport viewport,
        View view,
        ColorPixel clearColor,
        std::span<const Winding> winding
    ) const;

    void drawModel(
        Framebuffer& framebuffer,
        const Model& model,
        const Pose* pose,
        const Transform& transform,
        const Camera& camera, Viewport viewport,
        View view,
        Winding winding,
        RenderPass pass
    ) const;

    Framebuffer framebuffer_;
    SoftwareMeshProjector projector_;
    TriangleRasterizer rasterizer_;
};

}
