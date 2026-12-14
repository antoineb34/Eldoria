#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

#include "floor/FloorLoader.h"
#include "location/LocationLoader.h"
#include "map/LocationBatchBuilder.h"
#include "map/TerrainPicker.h"
#include "map/PlacementEditor.h"
#include "map/WorldStreamer.h"
#include "model/ModelLoader.h"
#include "model/ModelSystem.h"
#include "render/model/ModelManager.h"
#include "render/model/OwnedModels.h"
#include "render/scene/RenderScene.h"
#include "texture/TextureSystem.h"
#include "world/Region.h"
#include "world/World.h"


namespace eld::client
{

    struct PickedScenery
    {
        std::uint16_t regionId;
        std::size_t locationIndex;
    };

    class WorldScene
    {
    public:
        WorldScene(
            const eld::floor::FloorLoader& floors,
            const eld::location::LocationLoader& locations,
            eld::model::ModelLoader& models,
            eld::graphics::TextureSystem& textureSystem,
            eld::graphics::ModelSystem& modelSystem,
            eld::render::ModelManager& modelManager
        );


        ~WorldScene();


        void reset();


        void buildLoadedRegions(
            const eld::world::World& world,
            const eld::world::TerrainOrigin& sceneOrigin,
            eld::render::RenderScene& scene
        );


        void applyStreaming(
            const eld::world::World& world,
            const eld::runtime::map::WorldStreamingResult& streaming,
            const eld::world::TerrainOrigin& sceneOrigin,
            eld::render::RenderScene& scene
        );


        std::optional<eld::world::TilePosition> pickTerrainTile(
            const eld::render::RenderScene& scene,
            const eld::world::TerrainOrigin& sceneOrigin,
            float mouseX,
            float mouseY
        ) const;

        std::optional<PickedScenery> pickScenery(
            const eld::render::RenderScene& scene, float viewportX, float viewportY
        ) const;

        std::optional<eld::graphics::TerrainHit> pickPlacementTerrain(
            const eld::render::RenderScene& scene, const eld::world::TerrainOrigin& origin,
            float x, float y) const;

        int plane() const { return effectivePlane_; }
        void setPlane(int plane, const eld::world::World& world, const eld::world::TerrainOrigin& origin,
                      eld::render::RenderScene& scene);

        void publishPlacementUpdate(eld::runtime::map::PlacementUpdate update, eld::world::World& world,
                                    const eld::world::TerrainOrigin& origin, eld::render::RenderScene& scene);

        std::vector<eld::render::RenderObject> placementOverlay(
            const eld::world::Location& location, const eld::world::TerrainOrigin& origin,
            eld::render::OwnedModels& owner, const eld::math::Vec4& tint, bool ghost) const;

        std::size_t renderedRegionCount() const noexcept;


    private:
        struct SceneryPlacements
        {
            std::optional<std::size_t> direct;
            std::vector<eld::graphics::LocationIndexRange> ranges;
        };

        struct RenderedRegion
        {
            std::vector<std::size_t>
                objectSlots;

            eld::render::OwnedModels terrainModels;
            eld::render::OwnedModels sceneryModels;
            std::size_t terrainSlot;
            std::vector<SceneryPlacements> placements;
            std::vector<int> terrainLayers;
        };


        struct PreparedScenery {
            eld::render::OwnedModels models;
            std::vector<eld::render::RenderObject> objects;
            std::vector<SceneryPlacements> placements;
        };

        PreparedScenery prepareScenery(const eld::world::Region& region,
                                       const eld::world::TerrainOrigin& origin) const;
        void installScenery(RenderedRegion& region, PreparedScenery scenery, eld::render::RenderScene& scene);

        int effectivePlane_ = 0;

        std::size_t placeObject(
            eld::render::RenderObject object,
            eld::render::RenderScene& scene
        );


        void loadRegion(
            const eld::world::Region& region,
            const eld::world::TerrainOrigin& sceneOrigin,
            eld::render::RenderScene& scene
        );


        void unloadRegion(
            std::uint16_t regionId,
            eld::render::RenderScene& scene
        );


        const eld::floor::FloorLoader&
            floors_;

        const eld::location::LocationLoader&
            locations_;

        eld::model::ModelLoader&
            models_;

        eld::graphics::TextureSystem&
            textureSystem_;

        eld::graphics::ModelSystem&
            modelSystem_;

        eld::render::ModelManager&
            modelManager_;


        std::unordered_map<
            std::uint16_t,
            RenderedRegion
        > renderedRegions_;


        // Region objects may be removed while player/UI objects
        // remain in RenderScene. Reusing only region-owned slots
        // keeps all unrelated RenderScene indices stable.
        std::vector<std::size_t>
            freeObjectSlots_;
    };

}
