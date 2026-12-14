#include "WorldScene.h"

#include <algorithm>
#include <utility>

#include "map/LocationBatchBuilder.h"
#include "map/LocationBuilder.h"
#include "map/ScenePicker.h"
#include "map/TerrainBuilder.h"
#include "map/TerrainPicker.h"
#include "render/scene/RenderObject.h"


namespace eld::client
{
    namespace
    {
        constexpr int TerrainScenePlane = 0;
    }


    std::optional<eld::world::TilePosition> WorldScene::pickTerrainTile(
        const eld::render::RenderScene& scene,
        const eld::world::TerrainOrigin& sceneOrigin,
        float mouseX,
        float mouseY
    ) const {
        std::vector<eld::graphics::TerrainPickSurface> surfaces;
        surfaces.reserve(renderedRegions_.size());
        for (const auto& [id, region] : renderedRegions_) {
            const auto& object = scene.objects[region.terrainSlot];
            if (!object.visible) {
                continue;
            }
            if (const auto* model = modelManager_.find(object.model)) {
                surfaces.push_back({*model, object.transform.position, TerrainScenePlane});
            }
        }
        return eld::graphics::TerrainPicker{}.pick(surfaces, scene.camera, sceneOrigin, mouseX, mouseY);
    }


    std::optional<PickedScenery> WorldScene::pickScenery(
        const eld::render::RenderScene& scene, float viewportX, float viewportY
    ) const {
        const auto hit = eld::graphics::ScenePicker{}.pick(
            scene, modelManager_, textureSystem_.resources(), viewportX, viewportY);
        if (!hit) {
            return std::nullopt;
        }
        for (const auto& [regionId, region] : renderedRegions_) {
            const auto object = std::ranges::find(region.objectSlots, hit->objectIndex);
            if (object == region.objectSlots.end()) {
                continue;
            }

            const auto& placement = region.placements[object - region.objectSlots.begin()];
            if (placement.direct) {
                return PickedScenery{regionId, *placement.direct};
            }
            if (hit->meshIndex != 0) {
                break;
            }

            auto range = std::ranges::upper_bound(
                placement.ranges, hit->firstIndex, {}, &eld::graphics::LocationIndexRange::firstIndex);
            if (range != placement.ranges.begin()) {
                --range;
                if (hit->firstIndex - range->firstIndex < range->indexCount) {
                    return PickedScenery{regionId, range->locationIndex};
                }
            }
            break;
        }
        return std::nullopt;
    }


    WorldScene::WorldScene(
        const eld::floor::FloorLoader& floors,
        const eld::location::LocationLoader& locations,
        eld::model::ModelLoader& models,
        eld::graphics::TextureSystem& textureSystem,
        eld::graphics::ModelSystem& modelSystem,
        eld::render::ModelManager& modelManager
    )
        : floors_(
              floors
          ),
          locations_(
              locations
          ),
          models_(
              models
          ),
          textureSystem_(
              textureSystem
          ),
          modelSystem_(
              modelSystem
          ),
          modelManager_(
              modelManager
          )
    {
    }


    WorldScene::~WorldScene()
    {
        reset();
    }


    std::size_t
    WorldScene::renderedRegionCount() const noexcept
    {
        return
            renderedRegions_.size();
    }


    void WorldScene::reset()
    {
        renderedRegions_.clear();
        freeObjectSlots_.clear();
    }


    std::size_t WorldScene::placeObject(
        eld::render::RenderObject object,
        eld::render::RenderScene& scene
    )
    {
        while (
            !freeObjectSlots_.empty()
        ) {
            const std::size_t slot =
                freeObjectSlots_.back();

            freeObjectSlots_.pop_back();


            // If somebody externally rebuilt RenderScene,
            // silently discard stale reusable slots.
            if (
                slot >=
                scene.objects.size()
            ) {
                continue;
            }


            scene.objects[
                slot
            ] =
                std::move(
                    object
                );


            return slot;
        }


        const std::size_t slot =
            scene.objects.size();


        scene.objects.push_back(
            std::move(
                object
            )
        );


        return slot;
    }


    void WorldScene::loadRegion(
        const eld::world::Region& region,
        const eld::world::TerrainOrigin& sceneOrigin,
        eld::render::RenderScene& scene
    )
    {
        if (
            renderedRegions_.contains(
                region.id
            )
        ) {
            return;
        }


        RenderedRegion rendered{{}, eld::render::OwnedModels(modelManager_), 0, {}};
        std::vector<eld::render::RenderObject> objects;


        const auto& origin =
            region
                .terrain
                .origin();


        const float sceneOffsetX =
            static_cast<float>(
                origin.x -
                sceneOrigin.x
            );


        const float sceneOffsetZ =
            -static_cast<float>(
                origin.y -
                sceneOrigin.y
            );


        // ----------------------------------------------------
        // Terrain
        // ----------------------------------------------------

        eld::graphics::TerrainBuilder
            terrainBuilder;


        auto terrainModel =
            terrainBuilder.build(
                region.terrain,
                TerrainScenePlane,
                floors_,
                textureSystem_
            );


        const auto terrainHandle =
            rendered.models.create(std::move(terrainModel));


        eld::render::RenderObject
            terrainObject;


        terrainObject.model =
            terrainHandle;


        terrainObject.transform.position = {
            sceneOffsetX,
            0.0f,
            sceneOffsetZ
        };


        terrainObject.visible =
            true;


        objects.push_back(std::move(terrainObject));
        rendered.placements.emplace_back();


        // ----------------------------------------------------
        // Locations
        // ----------------------------------------------------

        eld::graphics::LocationBuilder
            locationBuilder;
        eld::render::OwnedModels variants(modelManager_);


        auto locationBuild =
            locationBuilder.build(
                region,
                TerrainScenePlane,
                locations_,
                models_,
                modelSystem_,
                variants
            );


        eld::graphics::LocationBatchBuilder
            locationBatchBuilder;


        auto locationBatchBuild =
            locationBatchBuilder.build(
                locationBuild.objects,
                modelManager_
            );


        // Location batches create new ModelResources owned by
        // this rendered Region.
        for (
            auto& batch :
            locationBatchBuild.batches
        ) {
            const auto handle =
                rendered.models.create(std::move(batch.model));
            rendered.placements.push_back({std::nullopt, std::move(batch.placements)});


            eld::render::RenderObject
                object;


            object.model =
                handle;


            object.transform.position = {
                sceneOffsetX,
                0.0f,
                sceneOffsetZ
            };


            object.visible =
                true;


            objects.push_back(std::move(object));
        }


        // Preserve the variants drawn directly. Batches own their copied geometry.
        for (
            auto& placed :
            locationBatchBuild
                .passthroughObjects
        ) {
            auto& object = placed.object;
            variants.transfer(object.model, rendered.models);
            rendered.placements.push_back({placed.locationIndex, {}});

            object.transform.position.x +=
                sceneOffsetX;

            object.transform.position.z +=
                sceneOffsetZ;


            objects.push_back(std::move(object));
        }


        variants.clear();

        // Prepare all allocations before publishing objects to the scene.
        rendered.objectSlots.reserve(objects.size());
        scene.objects.reserve(scene.objects.size() + objects.size());
        auto entry = renderedRegions_.emplace(region.id, std::move(rendered)).first;
        for (auto& object : objects) {
            entry->second.objectSlots.push_back(placeObject(std::move(object), scene));
        }
        entry->second.terrainSlot = entry->second.objectSlots.front();
    }


    void WorldScene::unloadRegion(
        std::uint16_t regionId,
        eld::render::RenderScene& scene
    )
    {
        const auto it =
            renderedRegions_.find(
                regionId
            );


        if (
            it ==
            renderedRegions_.end()
        ) {
            return;
        }


        auto& rendered =
            it->second;
        freeObjectSlots_.reserve(freeObjectSlots_.size() + rendered.objectSlots.size());


        // ----------------------------------------------------
        // Release scene slots.
        //
        // DO NOT erase from scene.objects:
        // doing so would shift player/UI object indices.
        // ----------------------------------------------------

        for (
            const std::size_t slot :
            rendered.objectSlots
        ) {
            if (
                slot >=
                scene.objects.size()
            ) {
                continue;
            }


            scene.objects[
                slot
            ] = {};
            scene.objects[slot].visible = false;


            freeObjectSlots_.push_back(
                slot
            );
        }


        renderedRegions_.erase(
            it
        );
    }


    void WorldScene::buildLoadedRegions(
        const eld::world::World& world,
        const eld::world::TerrainOrigin& sceneOrigin,
        eld::render::RenderScene& scene
    )
    {
        for (
            const auto id :
            world.loadedRegionIds()
        ) {
            const auto* region =
                world.region(
                    id
                );


            if (!region) {
                continue;
            }


            loadRegion(
                *region,
                sceneOrigin,
                scene
            );
        }
    }


    void WorldScene::applyStreaming(
        const eld::world::World& world,
        const eld::runtime::map::WorldStreamingResult& streaming,
        const eld::world::TerrainOrigin& sceneOrigin,
        eld::render::RenderScene& scene
    )
    {
        // Runtime WorldStreamer has already loaded incoming
        // Regions and unloaded outgoing Regions when this is
        // called.
        //
        // On the render side we unload first so their object
        // slots can immediately be reused by incoming Regions.
        // This all happens between frames.

        for (
            const auto id :
            streaming.unloaded
        ) {
            unloadRegion(
                id,
                scene
            );
        }


        for (
            const auto id :
            streaming.loaded
        ) {
            const auto* region =
                world.region(
                    id
                );


            if (!region) {
                continue;
            }


            loadRegion(
                *region,
                sceneOrigin,
                scene
            );
        }
    }

}
