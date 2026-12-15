#include "WorldScene.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

#include "map/LocationBatchBuilder.h"
#include "map/LocationBuilder.h"
#include "map/LocationModelBuilder.h"
#include "map/ScenePicker.h"
#include "map/TerrainBuilder.h"
#include "map/TerrainPicker.h"
#include "model/InventoryModel.h"
#include "render/scene/RenderObject.h"


namespace eld::client
{
    namespace
    {
        bool matchesTreePlacement(const TreeSceneBinding& binding, const eld::world::Location& location)
        {
            return location.id == binding.readyDefinition && location.tile == binding.anchor &&
                (location.shape == 10 || location.shape == 11);
        }

        const eld::item::ItemData* pileDefinition(
            const eld::item::ItemLoader& items, std::uint16_t nativeItem, std::uint32_t quantity
        ) {
            if (!items.contains(nativeItem)) {
                return nullptr;
            }

            const auto& base = items.data(nativeItem);
            const auto* selected = &base;
            std::uint32_t amount = 0;
            for (const auto& variant : base.stackVariants) {
                if (variant.itemId && variant.amount > amount && quantity >= variant.amount &&
                    items.contains(*variant.itemId)) {
                    selected = &items.data(*variant.itemId);
                    amount = variant.amount;
                }
            }
            return selected;
        }
    }


    std::optional<float> WorldScene::supportHeight(
        const eld::world::Terrain& terrain, eld::world::TilePosition tile, eld::world::TileLocalPosition local
    ) {
        std::optional<float> highest;
        for (std::size_t i = 0; i < terrain.sourcePlaneCount(); ++i) {
            const eld::world::TerrainLayerPosition layer{tile.x, tile.y, static_cast<int>(i)};
            if (!terrain.contains(layer)) {
                continue;
            }
            const auto& cell = terrain.tile(layer);
            if (cell.scenePlane != tile.plane || (!cell.surface.underlay && !cell.surface.overlay)) {
                continue;
            }
            const float height = terrain.heightAt(layer, local);
            highest = highest ? std::max(*highest, height) : height;
        }
        return highest;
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
                surfaces.push_back({*model, object.transform.position, effectivePlane_});
            }
        }
        return eld::graphics::TerrainPicker{}.pick(surfaces, scene.camera, sceneOrigin, mouseX, mouseY);
    }


    std::optional<SceneTarget> WorldScene::pickTarget(
        const eld::render::RenderScene& scene, float viewportX, float viewportY
    ) const {
        const auto hit = eld::graphics::ScenePicker{}.pick(
            scene, modelManager_, textureSystem_.resources(), viewportX, viewportY);
        if (!hit) {
            return std::nullopt;
        }
        for (const auto& [id, npc] : npcs_) {
            if (npc.slot == hit->objectIndex) {
                const auto& state = npc.confirmed;
                const auto& appearance = npcAppearances_.at(state.cacheDefinition);
                if (state.dying || !appearance->clickable) {
                    return std::nullopt;
                }
                return PickedNpc{id, state.generation, state.cacheDefinition};
            }
        }
        for (const auto& [id, tree] : trees_) {
            if (tree.slot == hit->objectIndex) {
                return tree.ref;
            }
        }
        for (const auto& [id, pile] : piles_) {
            if (pile.slot == hit->objectIndex) {
                return PickedGroundPile{id, pile.itemId};
            }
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
          ),
          pileOwners_(modelManager)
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
        trees_.clear();
        piles_.clear();
        fires_.clear();
        npcs_.clear();
        npcAppearances_.clear();
        pileOwners_.clear();
        pileModels_.clear();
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


    void WorldScene::releaseObject(std::size_t slot, eld::render::RenderScene& scene)
    {
        if (slot < scene.objects.size()) {
            scene.objects[slot] = {};
            scene.objects[slot].visible = false;
            freeObjectSlots_.push_back(slot);
        }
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
                effectivePlane_,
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
                effectivePlane_,
                locations_,
                models_,
                modelSystem_,
                variants
            );


        eld::graphics::LocationBatchBuilder
            locationBatchBuilder;


        std::erase_if(locationBuild.objects, [this, &region](const auto& placed) {
            return std::ranges::any_of(treeBindings_, [&](const auto& entry) {
                const auto& binding = entry.second;
                return binding.placement.regionId == region.id && binding.placement.locationIndex == placed.locationIndex &&
                    matchesTreePlacement(binding, region.locations[placed.locationIndex]);
            });
        });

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
        freeObjectSlots_.reserve(freeObjectSlots_.size() + rendered.objectSlots.size() + trees_.size() + piles_.size() + fires_.size() + npcs_.size());
        for (const auto slot : rendered.objectSlots) {
            releaseObject(slot, scene);
        }
        const auto retireRegionObject = [&](const auto& entry) {
            if (entry.second.region != regionId) {
                return false;
            }
            releaseObject(entry.second.slot, scene);
            return true;
        };
        std::erase_if(trees_, retireRegionObject);
        std::erase_if(piles_, retireRegionObject);
        std::erase_if(fires_, retireRegionObject);
        std::erase_if(npcs_, [&](const auto& entry) {
            const auto npcRegion = eld::world::World::regionCoordAt(entry.second.confirmed.tile);
            if (eld::world::World::regionId(npcRegion) != regionId) {
                return false;
            }
            releaseObject(entry.second.slot, scene);
            return true;
        });
        retirePileModels();

        renderedRegions_.erase(
            it
        );
    }


    void WorldScene::buildLoadedRegions(
        const eld::world::World& world,
        const eld::world::TerrainOrigin& sceneOrigin,
        eld::render::RenderScene& scene, int effectivePlane
    )
    {
        effectivePlane_ = effectivePlane;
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
        eld::render::RenderScene& scene, int effectivePlane
    )
    {
        if (effectivePlane != effectivePlane_) {
            while (!renderedRegions_.empty()) {
                unloadRegion(renderedRegions_.begin()->first, scene);
            }
            buildLoadedRegions(world, sceneOrigin, scene, effectivePlane);
            return;
        }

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

    void WorldScene::setTreeBindings(std::vector<TreeSceneBinding> bindings)
    {
        if (!renderedRegions_.empty()) {
            throw std::logic_error("Configure tree bindings before building the scene");
        }

        std::map<std::string, TreeSceneBinding, std::less<>> byKey;
        std::set<std::pair<std::uint16_t, std::size_t>> placements;
        for (auto& binding : bindings) {
            if (binding.placementKey.empty() || !locations_.contains(binding.readyDefinition) ||
                !locations_.contains(binding.stumpDefinition) ||
                !placements.emplace(binding.placement.regionId, binding.placement.locationIndex).second) {
                throw std::invalid_argument("Invalid or repeated tree scene binding: " + binding.placementKey);
            }
            auto key = binding.placementKey;
            if (!byKey.emplace(std::move(key), std::move(binding)).second) {
                throw std::invalid_argument("Repeated authored tree scene key");
            }
        }
        treeBindings_ = std::move(byKey);
    }

    void WorldScene::setFireFrame(std::uint32_t id, int plane, eld::render::ModelHandle model,
                                  eld::render::RenderScene& scene)
    {
        if (plane == effectivePlane_) {
            if (const auto slot = fires_.find(id); slot != fires_.end()) {
                scene.objects.at(slot->second.slot).model = model;
            }
        }
    }

    void WorldScene::presentFires(std::span<const VisibleFire> fires, std::uint16_t definitionId,
                                  const eld::world::World& world, const eld::world::TerrainOrigin& origin,
                                  eld::render::RenderScene& scene)
    {
        std::set<std::uint32_t> visible;
        for (const auto& fire : fires) {
            if (fire.tile.plane != effectivePlane_) {
                continue;
            }
            const auto* region = world.regionAt(fire.tile);
            if (!region || !renderedRegions_.contains(region->id)) {
                continue;
            }
            const auto height = supportHeight(region->terrain, fire.tile, {0.5f, 0.5f});
            if (!height) {
                continue;
            }
            const auto& definition = locations_.data(definitionId);
            if (definition.models.size() != 1) {
                throw std::runtime_error("Expected one native model for the skilling fire");
            }
            eld::render::RenderObject object{modelSystem_.get(definition.models.front().id), {}};
            object.transform.position = {
                static_cast<float>(fire.tile.x - origin.x) + 0.5f,
                *height,
                -(static_cast<float>(fire.tile.y - origin.y) + 0.5f),
            };
            constexpr float scale = 1.0f / 128.0f;
            object.transform.scale = {scale, scale, -scale};
            if (const auto slot = fires_.find(fire.id); slot != fires_.end()) {
                scene.objects.at(slot->second.slot) = object;
                slot->second.region = region->id;
            } else {
                fires_.emplace(fire.id, LiveFire{region->id, placeObject(object, scene)});
            }
            visible.insert(fire.id);
        }
        std::erase_if(fires_, [&](const auto& entry) {
            if (visible.contains(entry.first)) {
                return false;
            }
            releaseObject(entry.second.slot, scene);
            return true;
        });
    }

    void WorldScene::setGroundItemBindings(std::span<const GroundItemSceneBinding> bindings)
    {
        if (!piles_.empty()) {
            throw std::logic_error("Configure ground item bindings before presenting piles");
        }

        std::map<std::uint32_t, std::uint16_t> byId;
        for (const auto& binding : bindings) {
            if (!byId.emplace(binding.itemId, binding.nativeItem).second) {
                throw std::invalid_argument("Repeated ground item scene binding");
            }
        }
        itemBindings_ = std::move(byId);
    }

    std::vector<eld::graphics::ClassicMinimapSceneryOverride> WorldScene::minimapScenery() const
    {
        std::vector<eld::graphics::ClassicMinimapSceneryOverride> result;
        result.reserve(treeBindings_.size());
        for (const auto& [key, binding] : treeBindings_) {
            const auto placement = binding.placement;
            if (binding.anchor.plane != effectivePlane_ || !renderedRegions_.contains(placement.regionId)) {
                continue;
            }
            const auto live = std::ranges::find_if(trees_, [placement](const auto& entry) {
                return entry.second.region == placement.regionId &&
                    entry.second.locationIndex == placement.locationIndex;
            });
            std::optional<std::uint16_t> definition;
            if (live != trees_.end()) {
                definition = live->second.depleted ? binding.stumpDefinition : binding.readyDefinition;
            }
            result.push_back({placement.regionId, placement.locationIndex, definition});
        }
        return result;
    }

    void WorldScene::presentConfirmed(
        std::span<const ConfirmedTree> trees, std::span<const VisibleGroundPile> piles,
        const eld::item::ItemLoader& items, const eld::world::World& world,
        const eld::world::TerrainOrigin& sceneOrigin, eld::render::RenderScene& scene
    ) {
        scene.objects.reserve(scene.objects.size() + trees.size() + piles.size());
        std::set<std::uint32_t> keptTrees;
        for (const auto& tree : trees) {
            const auto binding = treeBindings_.find(tree.placementKey);
            if (binding == treeBindings_.end()) {
                continue;
            }
            const auto placement = binding->second.placement;
            const auto* region = world.region(placement.regionId);
            if (!region || !renderedRegions_.contains(placement.regionId) ||
                placement.locationIndex >= region->locations.size()) {
                continue;
            }
            const auto& location = region->locations[placement.locationIndex];
            if (tree.anchor != binding->second.anchor || tree.anchor.plane != effectivePlane_ ||
                !matchesTreePlacement(binding->second, location)) {
                continue;
            }

            const auto live = trees_.find(tree.ref.id);
            if (live != trees_.end() && live->second.ref.revision > tree.ref.revision) {
                keptTrees.insert(tree.ref.id);
                continue;
            }
            if (live != trees_.end() && live->second.region == placement.regionId &&
                live->second.locationIndex == placement.locationIndex && live->second.depleted == tree.depleted) {
                live->second.ref = tree.ref;
                keptTrees.insert(tree.ref.id);
                continue;
            }

            const auto definition = locations_.find(tree.depleted ? binding->second.stumpDefinition : binding->second.readyDefinition);
            if (!definition) {
                continue;
            }
            eld::render::OwnedModels owner(modelManager_);
            eld::graphics::LocationModelBuilder builder(models_, modelSystem_, owner);
            const auto shape = location.shape == 11 ? 10 : location.shape;
            const auto model = builder.build(location, *definition, shape, eld::world::quarterTurns(location.rotation));
            if (!model) {
                continue;
            }

            auto transform = eld::graphics::locationRenderTransform(*region, location);
            const auto& origin = region->terrain.origin();
            transform.position.x += static_cast<float>(origin.x - sceneOrigin.x);
            transform.position.z -= static_cast<float>(origin.y - sceneOrigin.y);
            eld::render::RenderObject object{*model, transform};
            if (live == trees_.end()) {
                auto entry = trees_.emplace(tree.ref.id, LiveTree{
                    tree.ref, placement.regionId, placement.locationIndex, tree.depleted, 0, std::move(owner)}).first;
                entry->second.slot = placeObject(object, scene);
            } else {
                const auto slot = live->second.slot;
                scene.objects.at(slot) = object;
                live->second = LiveTree{
                    tree.ref, placement.regionId, placement.locationIndex, tree.depleted, slot, std::move(owner)};
            }
            keptTrees.insert(tree.ref.id);
        }

        freeObjectSlots_.reserve(freeObjectSlots_.size() + trees_.size() + piles_.size());
        std::erase_if(trees_, [&](const auto& entry) {
            if (keptTrees.contains(entry.first)) {
                return false;
            }
            releaseObject(entry.second.slot, scene);
            return true;
        });

        std::map<std::pair<int, int>, std::vector<const VisibleGroundPile*>> byTile;
        for (const auto& pile : piles) {
            if (pile.tile.plane == effectivePlane_ && pile.quantity > 0) {
                byTile[{pile.tile.x, pile.tile.y}].push_back(&pile);
            }
        }

        std::set<std::uint32_t> keptPiles;
        for (auto& [tile, group] : byTile) {
            const auto* region = world.regionAt({tile.first, tile.second, effectivePlane_});
            if (!region || !renderedRegions_.contains(region->id)) {
                continue;
            }
            std::ranges::sort(group, {}, &VisibleGroundPile::id);

            const auto columns = static_cast<std::size_t>(std::ceil(std::sqrt(static_cast<double>(group.size()))));
            const float spacing = 0.8f / static_cast<float>(columns);
            for (std::size_t i = 0; i < group.size(); ++i) {
                const auto& pile = *group[i];
                const auto local = eld::world::TileLocalPosition{
                    0.1f + (static_cast<float>(i % columns) + 0.5f) * spacing,
                    0.1f + (static_cast<float>(i / columns) + 0.5f) * spacing};
                const auto height = supportHeight(region->terrain, pile.tile, local);
                const auto binding = itemBindings_.find(pile.itemId);
                const auto* definition = binding == itemBindings_.end()
                    ? nullptr : pileDefinition(items, binding->second, pile.quantity);
                if (!height || !definition || !definition->inventoryModelId) {
                    continue;
                }

                const auto variant = definition->id;
                auto cached = pileModels_.find(variant);
                if (cached == pileModels_.end()) {
                    const auto appearance = eld::graphics::prepareInventoryModel(*definition, models_);
                    if (!appearance) {
                        continue;
                    }
                    cached = pileModels_.emplace(variant, modelSystem_.create(*appearance, pileOwners_)).first;
                }

                const auto& model = modelManager_.get(cached->second);
                if (!model.bounds) {
                    continue;
                }
                const auto& bounds = *model.bounds;
                const float width = std::max(bounds.maximum.x - bounds.minimum.x, bounds.maximum.z - bounds.minimum.z);
                const float scale = width > 0.0f ? std::min(1.0f / 128.0f, spacing * 0.70f / width) : 1.0f / 128.0f;
                const auto center = (bounds.minimum + bounds.maximum) * 0.5f;
                eld::render::RenderObject object{cached->second, {}};
                object.transform.position = {
                    static_cast<float>(pile.tile.x - sceneOrigin.x) + local.x - center.x * scale,
                    *height - bounds.minimum.y * scale,
                    -(static_cast<float>(pile.tile.y - sceneOrigin.y) + local.y) + center.z * scale,
                };
                object.transform.scale = {scale, scale, -scale};

                const auto live = piles_.find(pile.id);
                if (live == piles_.end()) {
                    auto entry = piles_.emplace(pile.id, LivePile{region->id, 0, variant, pile.itemId}).first;
                    entry->second.slot = placeObject(object, scene);
                } else {
                    scene.objects.at(live->second.slot) = object;
                    live->second = {region->id, live->second.slot, variant, pile.itemId};
                }
                keptPiles.insert(pile.id);
            }
        }

        std::erase_if(piles_, [&](const auto& entry) {
            if (keptPiles.contains(entry.first)) {
                return false;
            }
            releaseObject(entry.second.slot, scene);
            return true;
        });
        retirePileModels();
    }

    void WorldScene::retirePileModels()
    {
        if (pileModels_.empty()) {
            return;
        }
        std::set<std::uint16_t> usedVariants;
        for (const auto& [id, pile] : piles_) {
            usedVariants.insert(pile.modelVariant);
        }
        std::erase_if(pileModels_, [&](const auto& entry) {
            if (usedVariants.contains(entry.first)) {
                return false;
            }
            pileOwners_.retire(entry.second);
            return true;
        });
    }

}
