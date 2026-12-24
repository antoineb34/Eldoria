#include "SoftwareRenderer.h"
#include "render/pipeline/RenderQueue.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "render/model/Pose.h"

namespace eld::render {

void SoftwareRenderer::draw(const Scene& scene) {
    const auto channel = [](float value) {
        return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
    };
    auto color = scene.clearColor;
    if (scene.environment) {
        const auto& fog = scene.environment->fogColor;
        color = {fog.x, fog.y, fog.z, color.w};
    }
    renderInto(framebuffer_, scene, View::World,
               {channel(color.x), channel(color.y), channel(color.z), channel(color.w)}, {});
}

Framebuffer SoftwareRenderer::render(
    const Scene& scene,
    ColorPixel clearColor,
    std::span<const Winding> winding
) const {
    Framebuffer framebuffer;
    renderInto(framebuffer, scene, View::Preview, clearColor, winding);
    return framebuffer;
}

void SoftwareRenderer::renderInto(
    Framebuffer& framebuffer,
    const Scene& scene,
    View view,
    ColorPixel clearColor,
    std::span<const Winding> winding
) const {
    framebuffer.resize(scene.camera.viewportWidth, scene.camera.viewportHeight);
    framebuffer.clear(clearColor);

    if (scene.camera.viewportWidth == 0 || scene.camera.viewportHeight == 0) {
        return;
    }

    const auto drawObject = [&](std::size_t i, RenderPass pass) {
        const auto& object = scene.objects[i];
        if (!object.visible || !object.model) return;
        if (object.pose) object.pose->requireModel(object.model);
        drawModel(framebuffer, *object.model, object.pose.get(), object.transform, scene.camera, view,
                  i < winding.size() ? winding[i] : Winding::Default, pass);
    };
    if (view == View::Preview) {
        for (std::size_t i = 0; i < scene.objects.size(); ++i)
            drawObject(i, RenderPass::Preview);
        return;
    }

    const RenderQueue queue(scene);
    for (const auto& item : queue.items) drawObject(item.index, item.pass);
}

void SoftwareRenderer::drawModel(
    Framebuffer& framebuffer,
    const Model& model,
    const Pose* pose,
    const Transform& transform,
    const Camera& camera,
    View view,
    Winding winding,
    RenderPass pass
) const {
    const bool reverse = winding == Winding::Reversed;
    for (std::size_t index = 0; index < model.meshes.size(); ++index) {
        const auto& mesh = model.meshes[index];
        const auto projected = pose
            ? projector_.project(deformVertices(mesh, pose->meshes()[index]), transform, camera, view)
            : projector_.project(mesh.vertices, transform, camera, view);

        for (const auto& section : mesh.sections) {
            const auto& material = model.materials[section.materialIndex];
            if (!acceptsMaterial(pass, material.alphaMode)) continue;
            const auto endIndex = static_cast<std::size_t>(section.firstIndex) + section.indexCount;

            for (std::size_t index = section.firstIndex; index < endIndex; index += 3) {
                rasterizer_.drawTriangle(
                    framebuffer,
                    projected.vertices[mesh.indices[index]],
                    projected.vertices[mesh.indices[index + (reverse ? 2 : 1)]],
                    projected.vertices[mesh.indices[index + (reverse ? 1 : 2)]],
                    material,
                    section.depthBias
                );
            }
        }
    }
}

}
