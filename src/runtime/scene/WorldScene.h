#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>

#include "math/Vec3.h"
#include "world/World.h"
#include "world/WorldStreamer.h"
#include "graphics/texture/TextureLibrary.h"
#include "graphics/model/ModelLibrary.h"
#include "graphics/region/RegionBuilder.h"
#include "render/scene/Scene.h"
#include "render/camera/Camera.h"

namespace eld::asset
{
    class Assets;
}

namespace eld::runtime
{
    class WorldScene
    {
    public:
        explicit WorldScene(asset::Assets& assets);

        void update(const world::TilePosition& position);
        const render::Scene& prepareFrame(const render::Camera& camera);

        math::Vec3 focusPoint(
            const world::TilePosition& position
        ) const;

    private:
        void rebuildObjects();

        world::World world_;
        world::WorldStreamer streamer_;

        graphics::TextureLibrary textures_;
        graphics::ModelLibrary models_;
        graphics::RegionBuilder builder_;

        std::optional<world::TerrainOrigin> origin_;
        std::optional<int> plane_;

        std::map<std::uint16_t, graphics::RegionBuildResult> regions_;

        render::Scene scene_;
        std::size_t staticObjectCount_ = 0;
    };
}
