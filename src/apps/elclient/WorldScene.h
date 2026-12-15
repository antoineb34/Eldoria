#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <unordered_map>
#include <vector>

#include "floor/FloorLoader.h"
#include "item/ItemLoader.h"
#include "location/LocationLoader.h"
#include "map/ClassicMinimapMap.h"
#include "map/LocationBatchBuilder.h"
#include "map/TerrainPicker.h"
#include "map/PlacementEditor.h"
#include "map/WorldStreamer.h"
#include "math/Vec2.h"
#include "model/ModelLoader.h"
#include "model/ModelSystem.h"
#include "render/model/ModelManager.h"
#include "render/model/OwnedModels.h"
#include "render/scene/RenderScene.h"
#include "texture/TextureSystem.h"
#include "world/Region.h"
#include "world/World.h"


namespace eld::npc { class NpcLoader; }
namespace eld::sequence { class SequenceLoader; }

namespace eld::client
{

    struct PickedScenery
    {
        std::uint16_t regionId;
        std::size_t locationIndex;
    };

    struct WorldObjectRef
    {
        std::uint32_t id;
        std::uint64_t revision;
    };

    struct ConfirmedTree
    {
        WorldObjectRef ref;
        std::string_view placementKey;
        eld::world::TilePosition anchor;
        bool depleted;
    };

    struct VisibleGroundPile
    {
        std::uint32_t id;
        std::uint32_t itemId;
        std::uint32_t quantity;
        eld::world::TilePosition tile;
    };

    struct TreeSceneBinding
    {
        std::string placementKey;
        PickedScenery placement;
        eld::world::TilePosition anchor;
        std::uint16_t readyDefinition;
        std::uint16_t stumpDefinition;
    };

    struct PickedGroundPile
    {
        std::uint32_t id;
        std::uint32_t itemId;
    };

    struct VisibleFire
    {
        std::uint32_t id;
        eld::world::TilePosition tile;
    };

    struct GroundItemSceneBinding
    {
        std::uint32_t itemId;
        std::uint16_t nativeItem;
    };

    struct ConfirmedNpc
    {
        std::uint32_t id;
        std::uint32_t generation;
        std::uint16_t cacheDefinition;
        eld::world::TilePosition tile;
        eld::world::FacingDirection facing;
        bool dying;
    };

    struct NpcSwing
    {
        std::uint32_t id;
        std::uint32_t generation;
        std::uint64_t serial;
    };

    struct PickedNpc
    {
        std::uint32_t id;
        std::uint32_t generation;
        std::uint16_t cacheDefinition;
    };

    using SceneTarget = std::variant<PickedScenery, WorldObjectRef, PickedGroundPile, PickedNpc>;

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
            eld::render::RenderScene& scene, int effectivePlane = 0
        );


        void applyStreaming(
            const eld::world::World& world,
            const eld::runtime::map::WorldStreamingResult& streaming,
            const eld::world::TerrainOrigin& sceneOrigin,
            eld::render::RenderScene& scene, int effectivePlane = 0
        );


        std::optional<eld::world::TilePosition> pickTerrainTile(
            const eld::render::RenderScene& scene,
            const eld::world::TerrainOrigin& sceneOrigin,
            float mouseX,
            float mouseY
        ) const;

        // Configure authored bindings before building a scene for this cache.
        void setTreeBindings(std::vector<TreeSceneBinding> bindings);
        void setGroundItemBindings(std::span<const GroundItemSceneBinding> bindings);
        // Apply the complete tree and recipient-visible pile view after region streaming.
        void setFireFrame(std::uint32_t id, int plane, eld::render::ModelHandle model,
                          eld::render::RenderScene& scene);
        void presentFires(std::span<const VisibleFire> fires, std::uint16_t definitionId,
                          const eld::world::World& world, const eld::world::TerrainOrigin& origin,
                          eld::render::RenderScene& scene);
        void presentConfirmed(
            std::span<const ConfirmedTree> trees, std::span<const VisibleGroundPile> piles,
            const eld::item::ItemLoader& items, const eld::world::World& world,
            const eld::world::TerrainOrigin& sceneOrigin, eld::render::RenderScene& scene
        );

        // Apply a complete, recipient-visible list of living and dying NPCs.
        void presentNpcs(
            std::span<const ConfirmedNpc> npcs, std::span<const NpcSwing> swings,
            const eld::npc::NpcLoader& definitions, const eld::sequence::SequenceLoader& sequences,
            const eld::world::World& world, const eld::world::TerrainOrigin& sceneOrigin,
            eld::render::RenderScene& scene, std::uint16_t tickMilliseconds = 600
        );
        void updateNpcs(
            float elapsedSeconds, const eld::world::World& world,
            const eld::world::TerrainOrigin& sceneOrigin, eld::render::RenderScene& scene
        );
        void clearNpcs(eld::render::RenderScene& scene);

        // Top-left world viewport pixels from the current visible render object.
        std::optional<eld::math::Vec2> actorViewportAnchor(
            const eld::render::RenderScene& scene, std::size_t slot) const;
        std::optional<eld::math::Vec2> npcViewportAnchor(
            const eld::render::RenderScene& scene, std::uint32_t id, std::uint32_t generation) const;

        std::optional<SceneTarget> pickTarget(
            const eld::render::RenderScene& scene, float viewportX, float viewportY
        ) const;

        std::optional<PickedScenery> pickScenery(
            const eld::render::RenderScene& scene, float viewportX, float viewportY
        ) const;

        std::optional<eld::graphics::TerrainHit> pickPlacementTerrain(
            const eld::render::RenderScene& scene, const eld::world::TerrainOrigin& origin,
            float x, float y) const;

        static std::optional<float> supportHeight(
            const eld::world::Terrain& terrain, eld::world::TilePosition tile,
            eld::world::TileLocalPosition local
        );

        int plane() const { return effectivePlane_; }
        void setPlane(int plane, const eld::world::World& world, const eld::world::TerrainOrigin& origin,
                      eld::render::RenderScene& scene);

        void publishPlacementUpdate(eld::runtime::map::PlacementUpdate update, eld::world::World& world,
                                    const eld::world::TerrainOrigin& origin, eld::render::RenderScene& scene);

        std::vector<eld::render::RenderObject> placementOverlay(
            const eld::world::Location& location, const eld::world::TerrainOrigin& origin,
            eld::render::OwnedModels& owner, const eld::math::Vec4& tint, bool ghost) const;

        std::size_t renderedRegionCount() const noexcept;
        std::vector<eld::graphics::ClassicMinimapSceneryOverride> minimapScenery() const;


    private:
        struct LiveTree
        {
            WorldObjectRef ref;
            std::uint16_t region;
            std::size_t locationIndex;
            bool depleted;
            std::size_t slot;
            eld::render::OwnedModels models;
        };

        struct LivePile
        {
            std::uint16_t region;
            std::size_t slot;
            std::uint16_t modelVariant;
            std::uint32_t itemId;
        };

        struct LiveFire
        {
            std::uint16_t region;
            std::size_t slot;
        };

        struct NpcFrame
        {
            eld::render::ModelHandle model;
            float groundOffset;
            std::uint32_t endMilliseconds;
        };

        struct NpcAppearance
        {
            eld::render::OwnedModels models;
            NpcFrame base;
            bool clickable;
            std::vector<NpcFrame> idle;
            std::vector<NpcFrame> walk;
            std::vector<NpcFrame> attack;
            std::vector<NpcFrame> death;
        };

        struct LiveNpc
        {
            ConfirmedNpc confirmed;
            std::size_t slot;
            // East and north tile coordinates for interpolation between confirmed snapshots.
            eld::math::Vec2 position;
            eld::math::Vec2 stepStart;
            float stepSeconds = 0.0f;
            float remainingStepSeconds = 0.0f;
            float idleSeconds = 0.0f;
            float walkSeconds = 0.0f;
            float deathSeconds = 0.0f;
            std::uint64_t lastSwing = 0;
            std::optional<float> swingSeconds;
        };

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

        std::size_t placeObject(
            eld::render::RenderObject object,
            eld::render::RenderScene& scene
        );


        void releaseObject(std::size_t slot, eld::render::RenderScene& scene);
        void retirePileModels();
        const NpcAppearance* prepareNpcAppearance(
            std::uint16_t cacheDefinition, const eld::npc::NpcLoader& definitions,
            const eld::sequence::SequenceLoader& sequences
        );
        void updateNpcObject(
            const LiveNpc& npc, const eld::world::World& world, const eld::world::TerrainOrigin& sceneOrigin,
            eld::render::RenderObject& object
        ) const;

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
        int effectivePlane_ = 0;
        std::map<std::string, TreeSceneBinding, std::less<>> treeBindings_;
        std::map<std::uint32_t, LiveTree> trees_;
        std::map<std::uint32_t, std::uint16_t> itemBindings_;
        eld::render::OwnedModels pileOwners_;
        std::map<std::uint16_t, eld::render::ModelHandle> pileModels_;
        std::map<std::uint32_t, LivePile> piles_;
        std::map<std::uint32_t, LiveFire> fires_;
        std::map<std::uint16_t, std::optional<NpcAppearance>> npcAppearances_;
        std::map<std::uint32_t, LiveNpc> npcs_;
    };

}
