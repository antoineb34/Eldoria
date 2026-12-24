#include "WorldScene.h"
#include "assets/Assets.h"

#include <algorithm>
#include <cstddef>
#include <stdexcept>

namespace eld::runtime
{
    namespace
    {
        const render::Object& wallDecoration(
            const graphics::RegionDecoration& decoration,
            const math::Vec3& camera)
        {
            // The wall diagonal is defined in east/north coordinates.
            // In the runtime, positive render Z points south.
            const float east = decoration.anchor.x - camera.x;
            const float north = camera.z - decoration.anchor.z;
            const auto rotation = world::quarterTurns(decoration.rotation);
            const float x = (rotation == 1 || rotation == 2) ? -east : east;
            const float y = (rotation == 2 || rotation == 3) ? -north : north;
            return y <= x ? decoration.inset : decoration.outset;
        }
    }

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
        scene_.clearColor = {0.1f, 0.2f, 0.3f, 1.0f};
    }

    void WorldScene::update(const world::TilePosition& position)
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
            return;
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
                regions_.erase(id);
            }
        }

        if (!world_.regionAt(position))
        {
            throw std::runtime_error("Player region is unavailable");
        }

        if (planeChanged)
        {
            regions_.clear();
            plane_ = position.plane;
        }

        graphics::RegionBuildOptions options{};
        options.plane = static_cast<std::size_t>(position.plane);
        options.terrain = true;
        options.scenery = true;

        for (const auto id : world_.loadedRegionIds())
        {
            if (regions_.contains(id))
                continue;

            const auto& region = *world_.region(id);
            regions_.emplace(id, builder_.build(region, *origin_, options));
        }

        rebuildObjects();
    }

    void WorldScene::rebuildObjects()
    {
        auto& objects = scene_.objects;
        objects.clear();

        // Keep terrain indices stable. The renderer orders material passes.
        for (const auto& [id, region] : regions_)
        {
            if (region.terrain && region.terrain->object.model)
                objects.push_back(region.terrain->object);
        }

        for (const auto& [id, region] : regions_)
        {
            const auto& scenery = region.scenery.objects;
            objects.insert(objects.end(), scenery.begin(), scenery.end());
        }

        staticObjectCount_ = objects.size();
    }

    const render::Scene& WorldScene::prepareFrame(const render::Camera& camera)
    {
        scene_.camera = camera;

        // Only diagonal wall decorations depend on the camera. Keep a single
        // variant per placement, after the cached terrain and ordinary objects.
        auto& objects = scene_.objects;
        objects.resize(staticObjectCount_);
        for (const auto& [id, region] : regions_)
        {
            for (const auto& decoration : region.scenery.decorations)
                objects.push_back(wallDecoration(decoration, camera.position));
        }

        return scene_;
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
