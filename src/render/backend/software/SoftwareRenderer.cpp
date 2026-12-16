#include "SoftwareRenderer.h"

#include <cstddef>

#include "render/model/Pose.h"

namespace eld::render {

Framebuffer SoftwareRenderer::render(
    const RenderScene& scene,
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

        if (const auto& model = object.model) {
            if (object.pose) {
                object.pose->requireModel(model);
            }
            drawModel(framebuffer, *model, object.pose.get(), object.transform, scene.camera);
        }
    }

    return framebuffer;
}

void SoftwareRenderer::drawModel(
    Framebuffer& framebuffer,
    const RenderModel& model,
    const Pose* pose,
    const Transform& transform,
    const Camera& camera
) const {
    for (std::size_t index = 0; index < model.meshes.size(); ++index) {
        const auto& mesh = model.meshes[index];
        const auto projected = pose ? projector_.project(deformVertices(mesh, pose->meshes()[index]), transform, camera)
                                    : projector_.project(mesh.vertices, transform, camera);

        for (const auto& section : mesh.sections) {
            const auto& material = model.materials[section.materialIndex];
            const auto endIndex = static_cast<std::size_t>(section.firstIndex) + section.indexCount;

            for (std::size_t index = section.firstIndex; index < endIndex; index += 3) {
                rasterizer_.drawTriangle(
                    framebuffer,
                    projected.vertices[mesh.indices[index]],
                    projected.vertices[mesh.indices[index + 1]],
                    projected.vertices[mesh.indices[index + 2]],
                    material,
                    section.depthBias
                );
            }
        }
    }
}

}
