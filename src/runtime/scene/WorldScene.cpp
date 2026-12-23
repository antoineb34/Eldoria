#include "WorldScene.h"
#include "assets/Assets.h"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace eld::runtime
{
    WorldScene::WorldScene(asset::Assets& assets)
        : streamer_(
              world_,
              assets.regions,
              assets.locations),
          textures_(assets.textures),
          models_(assets.models, textures_),
          builder_(
              assets.floors,
              assets.models,
              textures_,
              models_)
    {
    }

    bool WorldScene::update(const world::TilePosition& position)
    {
        if (position.plane < 0 ||
            position.plane >= static_cast<int>(world::Region::PlaneCount))
        {
            throw std::invalid_argument("Invalid world plane");
        }

        const auto center = world::World::regionCoordAt(position);
        const auto regionId = world::World::regionId(center);

        if (!regionId)
        {
            throw std::invalid_argument("Invalid world position");
        }

        const bool centerChanged =
            world_.streamingCenter() != center;

        const bool planeChanged =
            plane_ != position.plane;

        if (!centerChanged && !planeChanged)
        {
            return false;
        }

        if (!origin_)
        {
            origin_ = world::Region::originFor(*regionId);
        }

        if (centerChanged)
        {
            const auto streaming = streamer_.update(position);

            if (!streaming.failures.empty())
            {
                throw std::runtime_error(
                    "Region loading failed: " +
                    streaming.failures.front().message);
            }

            for (const auto id : streaming.unloaded)
            {
                terrain_.erase(id);
            }
        }

        if (!world_.regionAt(position))
        {
            throw std::runtime_error("Player region is unavailable");
        }

        if (planeChanged)
        {
            terrain_.clear();
            plane_ = position.plane;
        }

        for (const auto id : world_.loadedRegionIds())
        {
            if (terrain_.contains(id))
            {
                continue;
            }

            const auto* region = world_.region(id);

            auto result = builder_.build(
                *region,
                *origin_,
                {
                    .plane = static_cast<std::size_t>(position.plane),
                    .terrain = true,
                    .scenery = false
                });

            if (result.terrain)
            {
                terrain_.emplace(
                    id,
                    std::move(result.terrain->object));
            }
        }

        return true;
    }

    std::vector<render::RenderObject> WorldScene::objects() const
    {
        std::vector<render::RenderObject> result;
        result.reserve(terrain_.size());

        for (const auto& entry : terrain_)
        {
            result.push_back(entry.second);
        }

        return result;
    }

    math::Vec3 WorldScene::focusPoint(
        const world::TilePosition& position) const
    {
        const auto* region = world_.regionAt(position);

        if (!region || !origin_)
        {
            throw std::runtime_error("World position is unavailable");
        }

        std::optional<float> height;

        for (int plane = 0;
             plane < static_cast<int>(world::Region::PlaneCount);
             ++plane)
        {
            const world::TerrainLayerPosition layer{
                position.x,
                position.y,
                plane
            };

            if (!region->contains(layer) ||
                region->tile(layer).scenePlane != position.plane)
            {
                continue;
            }

            const float candidate =
                region->heightAt(layer, {0.5f, 0.5f});

            height = height
                ? std::max(*height, candidate)
                : candidate;
        }

        if (!height)
        {
            throw std::runtime_error(
                "World position has no terrain layer");
        }

        return {
            static_cast<float>(position.x - origin_->x) + 0.5f,
            *height,
            static_cast<float>(origin_->y - position.y) - 0.5f
        };
    }
}
