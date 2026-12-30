#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include "render/camera/CameraView.h"
#include "render/model/Pose.h"
#include "render/pipeline/RenderPass.h"
#include "render/scene/Scene.h"

namespace eld::render {

// Preserve scene indices for raycasts, identifier passes and winding overrides.
// Only transparent objects are sorted. A model with both kinds of section is
// submitted twice with disjoint material filters.
struct RenderQueue {
    struct Item {
        std::size_t index;
        RenderPass pass;
        float depth = 0;
        bool continuation = false;
    };

    std::vector<Item> items;

    explicit RenderQueue(const Scene& scene, const Camera& camera, Viewport viewport, bool preview = false) {
        items.reserve(scene.objects.size());
        std::vector<Item> blended;
        std::vector<Item> overlays;
        const auto forward = buildCameraView(camera, viewport).forward;
        for (std::size_t i = 0; i < scene.objects.size(); ++i) {
            const auto& object = scene.objects[i];
            if (!object.visible) continue;
            if (object.overlay) {
                overlays.push_back({i, RenderPass::Overlay});
                continue;
            }
            if (preview || !object.model) {
                items.push_back({i, preview ? RenderPass::Preview : RenderPass::Solid});
                continue;
            }

            const auto& model = *object.model;
            bool solid = model.meshes.empty();
            bool transparent = false;
            for (const auto& mesh : model.meshes) {
                if (mesh.sections.empty()) solid = true;
                for (const auto& section : mesh.sections) {
                    if (model.materials.at(section.materialIndex).alphaMode == AlphaMode::Blended)
                        transparent = true;
                    else
                        solid = true;
                    if (solid && transparent) break;
                }
                if (solid && transparent) break;
            }
            if (solid) items.push_back({i, RenderPass::Solid});
            if (!transparent) continue;

            const auto& bounds = object.pose ? object.pose->bounds() : model.bounds;
            const auto center = bounds ? buildModelMatrix(object.transform).transformPoint(
                (bounds->minimum + bounds->maximum) * 0.5f) : object.transform.position;
            const float depth = (center - camera.position).dot(forward);
            blended.push_back({i, RenderPass::Transparent, std::isfinite(depth) ? depth : 0.0f, solid});
        }
        std::stable_sort(blended.begin(), blended.end(), [](const Item& a, const Item& b) {
            return a.depth > b.depth;
        });
        items.insert(items.end(), blended.begin(), blended.end());
        items.insert(items.end(), overlays.begin(), overlays.end());
    }
};

}
