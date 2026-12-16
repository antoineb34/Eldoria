#pragma once

#include "Framebuffer.h"
#include "SoftwareMeshProjector.h"
#include "render/model/RenderModel.h"

namespace eld::render {

class TriangleRasterizer {
public:
    void drawTriangle(
        Framebuffer& framebuffer,
        const SoftwareProjectedVertex& a,
        const SoftwareProjectedVertex& b,
        const SoftwareProjectedVertex& c,
        const eld::render::RenderMaterial& material,
        float depthBias = 0.0f
    ) const;
};

}
