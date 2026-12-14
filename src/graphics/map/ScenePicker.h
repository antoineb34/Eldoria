#pragma once

#include <cstddef>
#include <optional>

#include "render/model/ModelManager.h"
#include "render/scene/RenderScene.h"
#include "render/texture/TextureManager.h"

namespace eld::graphics {

// An index into this frame's submitted scene. The scene owner resolves it to
// a placement or visible pile before servicing later resource changes.
struct ScenePickHit {
    std::size_t objectIndex;
    std::size_t meshIndex;
    std::size_t firstIndex;
    float depth;
};

class ScenePicker {
public:
    std::optional<ScenePickHit> pick(
        const eld::render::RenderScene& scene,
        const eld::render::ModelManager& models,
        const eld::render::TextureManager& textures,
        float viewportX,
        float viewportY
    ) const;
};

}
