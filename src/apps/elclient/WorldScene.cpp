#include "WorldScene.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

#include "map/LocationBatchBuilder.h"
#include "map/LocationBuilder.h"
#include "map/ScenePicker.h"
#include "map/TerrainBuilder.h"
#include "map/TerrainPicker.h"
#include "render/scene/RenderObject.h"


namespace eld::client
{



    std::optional<eld::world::TilePosition> WorldScene::pickTerrainTile(
        const eld::render::RenderScene& scene,
        const eld::world::TerrainOrigin& sceneOrigin,
        float mouseX,
        float mouseY
    ) const {
        const auto hit = pickPlacementTerrain(scene, sceneOrigin, mouseX, mouseY);
        return hit ? std::optional{hit->tile} : std::nullopt;
    }

    std::optional<eld::graphics::TerrainHit> WorldScene::pickPlacementTerrain(
        const eld::render::RenderScene& scene, const eld::world::TerrainOrigin& sceneOrigin,
        float mouseX, float mouseY) const
    {
        std::vector<eld::graphics::TerrainPickSurface> surfaces;
        surfaces.reserve(renderedRegions_.size());
        for (const auto& [id, region] : renderedRegions_) {
            const auto& object = scene.objects[region.terrainSlot];
            if (!object.visible) {
                continue;
            }
            if (const auto* model = modelManager_.find(object.model)) {
                surfaces.push_back({*model, object.transform.position, effectivePlane_, region.terrainLayers});
            }
        }
        return eld::graphics::TerrainPicker{}.pickLayer(surfaces, scene.camera, sceneOrigin, mouseX, mouseY);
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


        RenderedRegion rendered{{}, eld::render::OwnedModels(modelManager_),
                                eld::render::OwnedModels(modelManager_), 0, {}, {}};
        const auto origin = region.terrain.origin();
        auto terrain = eld::graphics::TerrainBuilder{}.build(region.terrain, effectivePlane_, floors_,
                                                             textureSystem_, &rendered.terrainLayers);
        auto scenery = prepareScenery(region, sceneOrigin);
        if (terrain.meshes.empty()) {
            rendered.terrainSlot = placeObject({.visible = false}, scene);
        } else {
            const auto handle = rendered.terrainModels.create(std::move(terrain));
            eld::render::RenderObject object{.model = handle, .transform = {}};
            object.transform.position = {float(origin.x - sceneOrigin.x), 0, float(sceneOrigin.y - origin.y)};
            rendered.terrainSlot = placeObject(object, scene);
        }
        rendered.objectSlots.push_back(rendered.terrainSlot);
        rendered.placements.emplace_back();
        auto& entry = renderedRegions_.emplace(region.id, std::move(rendered)).first->second;
        installScenery(entry, std::move(scenery), scene);
    }

    WorldScene::PreparedScenery WorldScene::prepareScenery(
        const eld::world::Region& region, const eld::world::TerrainOrigin& sceneOrigin) const
    {
        PreparedScenery result{eld::render::OwnedModels(modelManager_), {}, {}};
        eld::render::OwnedModels variants(modelManager_);
        const auto origin = region.terrain.origin();
        const eld::math::Vec3 offset{float(origin.x - sceneOrigin.x), 0, float(sceneOrigin.y - origin.y)};
        auto locations = eld::graphics::LocationBuilder{}.build(region, effectivePlane_, locations_,
                                                               models_, modelSystem_, variants);
        auto batches = eld::graphics::LocationBatchBuilder{}.build(locations.objects, modelManager_);
        for (auto& batch : batches.batches) {
            eld::render::RenderObject object{.model = result.models.create(std::move(batch.model)), .transform = {}};
            object.transform.position = offset;
            result.objects.push_back(object);
            result.placements.push_back({std::nullopt, std::move(batch.placements)});
        }
        for (auto& placed : batches.passthroughObjects) {
            variants.transfer(placed.object.model, result.models);
            placed.object.transform.position = placed.object.transform.position + offset;
            result.objects.push_back(placed.object);
            result.placements.push_back({placed.locationIndex, {}});
        }
        return result;
    }

    void WorldScene::installScenery(RenderedRegion& region, PreparedScenery scenery, eld::render::RenderScene& scene)
    {
        region.objectSlots.reserve(1 + scenery.objects.size());
        region.placements.reserve(1 + scenery.objects.size());
        scene.objects.reserve(scene.objects.size() + scenery.objects.size());
        freeObjectSlots_.reserve(freeObjectSlots_.size() + region.objectSlots.size());
        for (std::size_t index = 1; index < region.objectSlots.size(); ++index) {
            const auto slot = region.objectSlots[index];
            scene.objects[slot].visible = false;
            freeObjectSlots_.push_back(slot);
        }
        region.objectSlots.resize(1);
        region.placements.resize(1);
        region.sceneryModels = std::move(scenery.models);
        for (std::size_t index = 0; index < scenery.objects.size(); ++index) {
            region.objectSlots.push_back(placeObject(scenery.objects[index], scene));
            region.placements.push_back(std::move(scenery.placements[index]));
        }
    }

    void WorldScene::publishPlacementUpdate(eld::runtime::map::PlacementUpdate update, eld::world::World& world,
                                          const eld::world::TerrainOrigin& origin, eld::render::RenderScene& scene)
    {
        struct PreparedTerrain {
            RenderedRegion* region;
            eld::render::OwnedModels models;
            std::vector<int> layers;
            eld::render::RenderObject object;
        };
        std::vector<std::pair<RenderedRegion*, PreparedScenery>> prepared;
        std::vector<PreparedTerrain> ground;
        std::size_t incoming = 0;
        std::size_t outgoing = 0;
        for (const auto& region : update.regions) {
            if (!world.region(region.id)) {
                throw std::invalid_argument("Authoring update replaces an unloaded region");
            }
            const auto current = renderedRegions_.find(region.id);
            if (current == renderedRegions_.end()) {
                continue;
            }
            if (update.terrain.contains(region.id)) {
                PreparedTerrain terrain{&current->second, eld::render::OwnedModels(modelManager_), {}, {}};
                auto resource = eld::graphics::TerrainBuilder{}.build(region.terrain, effectivePlane_, floors_,
                                                                     textureSystem_, &terrain.layers);
                terrain.object.visible = !resource.meshes.empty();
                if (terrain.object.visible) {
                    const auto local = region.terrain.origin();
                    terrain.object.model = terrain.models.create(std::move(resource));
                    terrain.object.transform.position = {float(local.x - origin.x), 0, float(origin.y - local.y)};
                }
                ground.push_back(std::move(terrain));
            }
            if (update.scenery.contains(region.id)) {
                auto scenery = prepareScenery(region, origin);
                current->second.objectSlots.reserve(scenery.objects.size() + 1);
                current->second.placements.reserve(scenery.objects.size() + 1);
                incoming += scenery.objects.size();
                outgoing += current->second.objectSlots.size();
                prepared.emplace_back(&current->second, std::move(scenery));
            }
        }
        scene.objects.reserve(scene.objects.size() + incoming);
        freeObjectSlots_.reserve(freeObjectSlots_.size() + outgoing);
        for (auto& region : update.regions) {
            auto* current = world.region(region.id);
            current->collision = std::move(region.collision);
            if (update.terrain.contains(region.id)) {
                current->terrain = std::move(region.terrain);
            }
            if (update.scenery.contains(region.id)) {
                current->locations = std::move(region.locations);
            }
        }
        for (auto& terrain : ground) {
            scene.objects[terrain.region->terrainSlot] = terrain.object;
            terrain.region->terrainModels = std::move(terrain.models);
            terrain.region->terrainLayers = std::move(terrain.layers);
        }
        for (auto& [region, scenery] : prepared) {
            installScenery(*region, std::move(scenery), scene);
        }
    }


    void WorldScene::setPlane(int plane, const eld::world::World& world,
                              const eld::world::TerrainOrigin& origin, eld::render::RenderScene& scene)
    {
        if (plane != effectivePlane_) {
            while (!renderedRegions_.empty()) {
                unloadRegion(renderedRegions_.begin()->first, scene);
            }
            effectivePlane_ = plane;
            buildLoadedRegions(world, origin, scene);
        }
    }

    std::vector<eld::render::RenderObject> WorldScene::placementOverlay(
        const eld::world::Location& location, const eld::world::TerrainOrigin& origin,
        eld::render::OwnedModels& owner, const eld::math::Vec4& tint, bool ghost) const
    {
        eld::render::OwnedModels source(modelManager_);
        auto build = eld::graphics::LocationBuilder{}.build(origin, std::span(&location, 1),
            effectivePlane_, locations_, models_, modelSystem_, source);
        std::vector<eld::render::RenderObject> result;
        for (auto& instance : build.objects) {
            auto resource = modelManager_.get(instance.object.model);
            for (auto& material : resource.materials) {
                material.unlit = true;
                if (ghost) {
                    material.alphaMode = eld::render::AlphaMode::Blended;
                }
            }
            for (auto& mesh : resource.meshes) {
                for (auto& vertex : mesh.vertices) {
                    vertex.color = {tint.x, tint.y, tint.z, vertex.color.w * tint.w};
                }
            }
            instance.object.model = owner.create(std::move(resource));
            instance.object.overlay = true;
            result.push_back(instance.object);
        }
        return result;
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
