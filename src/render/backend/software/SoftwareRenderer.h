#pragma once

#include <span>

#include "Framebuffer.h"
#include "SoftwareMeshProjector.h"
#include "TriangleRasterizer.h"
#include "render/backend/Backend.h"
#include "render/pipeline/RenderPass.h"
#include "render/scene/Scene.h"

namespace eld::render {

class SoftwareRenderer : public Backend {
public:
    void draw(const Scene& scene) override;
    [[nodiscard]] const Framebuffer& framebuffer() const { return framebuffer_; }

    // Optional per-object winding overrides for scenes with mixed conventions.
    enum class Winding { Default, Reversed };

    [[nodiscard]] Framebuffer render(
        const Scene& scene,
        ColorPixel clearColor = {},
        std::span<const Winding> winding = {}
    ) const;

private:
    using View = SoftwareMeshProjector::View;

    void renderInto(
        Framebuffer& framebuffer,
        const Scene& scene,
        View view,
        ColorPixel clearColor,
        std::span<const Winding> winding
    ) const;

    void drawModel(
        Framebuffer& framebuffer,
        const Model& model,
        const Pose* pose,
        const Transform& transform,
        const Camera& camera,
        View view,
        Winding winding,
        RenderPass pass
    ) const;

    Framebuffer framebuffer_;
    SoftwareMeshProjector projector_;
    TriangleRasterizer rasterizer_;
};

}
