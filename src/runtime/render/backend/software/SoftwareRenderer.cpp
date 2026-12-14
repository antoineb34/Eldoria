#include "SoftwareRenderer.h"

#include <cstddef>

namespace eld::render {

Framebuffer SoftwareRenderer::render(
    const RenderScene& scene,
    const ModelManager& models,
    const TextureManager& textures,
    ColorPixel clearColor
) const {
    Framebuffer framebuffer;
    framebuffer.resize(scene.camera.viewportWidth, scene.camera.viewportHeight);
    framebuffer.clear(clearColor);

    if (scene.camera.viewportWidth == 0 || scene.camera.viewportHeight == 0) {
        return framebuffer;
    }

    for (const auto& object : scene.objects) {
        if (!object.visible) {
            continue;
        }

        if (const auto* model = models.find(object.model)) {
            drawModel(framebuffer, *model, object.transform, scene.camera, textures);
        }
    }

    return framebuffer;
}

void SoftwareRenderer::drawModel(
    Framebuffer& framebuffer,
    const ModelResource& model,
    const Transform& transform,
    const Camera& camera,
    const TextureManager& textures
) const {
    for (const auto& mesh : model.meshes) {
        const auto projected = projector_.project(mesh, transform, camera);

        for (const auto& section : mesh.sections) {
            const auto& material = model.materials[section.materialIndex];
            const auto* texture = material.texture ? textures.find(*material.texture) : nullptr;
            const auto endIndex = static_cast<std::size_t>(section.firstIndex) + section.indexCount;

            for (std::size_t index = section.firstIndex; index < endIndex; index += 3) {
                rasterizer_.drawTriangle(
                    framebuffer,
                    projected.vertices[mesh.indices[index]],
                    projected.vertices[mesh.indices[index + 1]],
                    projected.vertices[mesh.indices[index + 2]],
                    material,
                    texture,
                    section.depthBias
                );
            }
        }
    }
}

}
