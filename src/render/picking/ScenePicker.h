#pragma once

#include <cstddef>
#include <optional>

#include "render/scene/RenderScene.h"

namespace eld::render {

// Identifies geometry in this frame's submitted scene.
struct ScenePickHit {
    std::size_t objectIndex;
    std::size_t meshIndex;
    std::size_t firstIndex;
    float depth;
};


enum class PickingProjection {
    LitWorld,
    ModelPreview,
    // Match preview rasterization for surface inspection. Pixel centers are
    // (column + 0.5, row + 0.5). The two renderers differ on tied depths.
    SoftwarePreview,
    OpenGLPreview
};

class ScenePicker {
public:
    std::optional<ScenePickHit> pick(
        const RenderScene& scene,
        float viewportX,
        float viewportY, PickingProjection projection = PickingProjection::LitWorld
    ) const;
};

}
