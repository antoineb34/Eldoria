#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include "math/Vec3.h"
#include "world/World.h"
#include "world/WorldStreamer.h"
#include "graphics/texture/TextureLibrary.h"
#include "graphics/model/ModelLibrary.h"
#include "graphics/region/RegionBuilder.h"
#include "render/scene/RenderObject.h"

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

        bool update(const world::TilePosition& position);

        std::vector<render::RenderObject> objects() const;

        math::Vec3 focusPoint(
            const world::TilePosition& position
        ) const;

    private:
        world::World world_;
        world::WorldStreamer streamer_;

        graphics::TextureLibrary textures_;
        graphics::ModelLibrary models_;
        graphics::RegionBuilder builder_;

        std::optional<world::TerrainOrigin> origin_;
        std::optional<int> plane_;

        std::map<std::uint16_t, render::RenderObject> terrain_;
    };
}
