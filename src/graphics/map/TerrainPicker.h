#pragma once

#include <optional>
#include <span>

#include "render/camera/Camera.h"
#include "render/model/ModelResource.h"
#include "world/Position.h"

namespace eld::graphics {

struct TerrainPickSurface {
    // Region-local terrain geometry and its translation into the active scene.
    const eld::render::ModelResource& model;
    eld::math::Vec3 sceneOffset;
    int effectivePlane;
    std::span<const int> meshSourcePlanes{};
};

struct TerrainHit {
    eld::world::TilePosition tile;
    int sourcePlane;
    // Absolute east, north and world elevation at the rendered triangle.
    eld::math::Vec3 worldPosition;
};

class TerrainPicker {
public:
    std::optional<TerrainHit> pickLayer(
        std::span<const TerrainPickSurface> surfaces,
        const eld::render::Camera& camera,
        const eld::world::TerrainOrigin& sceneOrigin,
        float mouseX,
        float mouseY
    ) const;
    std::optional<eld::world::TilePosition> pick(
        std::span<const TerrainPickSurface> surfaces,
        const eld::render::Camera& camera,
        const eld::world::TerrainOrigin& sceneOrigin,
        float mouseX,
        float mouseY
    ) const;
};

}
