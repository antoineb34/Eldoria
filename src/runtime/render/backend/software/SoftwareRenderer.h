#pragma once

#include "Framebuffer.h"
#include "SoftwareMeshProjector.h"
#include "TriangleRasterizer.h"
#include "render/model/ModelManager.h"
#include "render/scene/RenderScene.h"
#include "render/texture/TextureManager.h"

namespace eld::render {

class SoftwareRenderer {
public:
    [[nodiscard]] Framebuffer render(
        const RenderScene& scene,
        const ModelManager& models,
        const TextureManager& textures,
        ColorPixel clearColor = {}
    ) const;

private:
    void drawModel(
        Framebuffer& framebuffer,
        const ModelResource& model,
        const Transform& transform,
        const Camera& camera,
        const TextureManager& textures
    ) const;

    SoftwareMeshProjector projector_;
    TriangleRasterizer rasterizer_;
};

}
