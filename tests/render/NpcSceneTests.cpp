#include <algorithm>
#include <array>
#include <cstdlib>
#include <utility>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "PlayerAppearanceBuilder.h"
#include "PlayerWorkPose.h"
#include "WorldScene.h"
#include "model/WoodcuttingPresentation.h"
#include "../../src/apps/StarterFiremaking.h"
#include "../../src/apps/StarterMining.h"
#include "../../src/apps/OakwatchMelee.h"
#include "../../src/apps/OakwatchWoodcutting.h"
#include "animation/AnimationFrameTable.h"
#include "animation/AnimationLoader.h"
#include "npc/NpcLoader.h"
#include "map/RegionProvider.h"
#include "render/animation/AnimationPlayer.h"
#include "sequence/SequenceLoader.h"

namespace {

using eld::app::oakwatch::melee::NativeGoblin;
using eld::client::ConfirmedNpc;
using eld::client::NpcSwing;
using eld::client::PickedNpc;
using eld::client::WorldScene;
using eld::world::FacingDirection;
using eld::world::TilePosition;

constexpr eld::world::TerrainOrigin Origin{3200, 3200};
constexpr TilePosition Home{3228, 3234, 0};

eld::world::World flatWorld(std::uint16_t underlay = 0)
{
    constexpr std::size_t Size = eld::world::World::RegionSize;
    eld::world::Tile tile;
    tile.surface.underlay = underlay;
    eld::world::World world;
    world.insertRegion({
        eld::world::World::regionId({50, 50}).value(),
        {Origin, Size, Size, 1, std::vector<float>((Size + 1) * (Size + 1)),
            std::vector<eld::world::Tile>(Size * Size, tile)},
        {},
    });
    return world;
}

void lookAtNpc(eld::render::RenderScene& scene, const eld::render::ModelManager& models,
               const eld::render::RenderObject& npc)
{
    const auto& bounds = models.get(npc.model).bounds;
    REQUIRE(bounds);
    const float middle = (bounds->minimum.y + bounds->maximum.y) * npc.transform.scale.y / 2.0f;
    scene.camera.viewportWidth = 160;
    scene.camera.viewportHeight = 120;
    scene.camera.position = npc.transform.position + eld::math::Vec3{0, middle, 4};
}

eld::math::Vec2 findNpcPixel(const WorldScene& view, const eld::render::RenderScene& scene,
                            std::uint32_t id, std::uint32_t generation)
{
    for (int y = 42; y < 79; y += 2) {
        for (int x = 62; x < 99; x += 2) {
            const auto hit = view.pickTarget(scene, static_cast<float>(x), static_cast<float>(y));
            if (const auto* npc = hit ? std::get_if<PickedNpc>(&*hit) : nullptr) {
                CHECK(npc->id == id);
                CHECK(npc->generation == generation);
                CHECK(npc->cacheDefinition == NativeGoblin);
                return {static_cast<float>(x), static_cast<float>(y)};
            }
        }
    }
    FAIL("Native goblin has no pickable visible pixels");
}

} // namespace

TEST_CASE("Local scene picks native live NPCs and retires exact generations")
{
    const auto* cachePath = std::getenv("ELDORIA_NPC_TEST_CACHE");
    if (!cachePath) {
        SKIP("Set ELDORIA_NPC_TEST_CACHE to the native cache");
    }

    const eld::cache::Cache cache(cachePath);
    const eld::floor::FloorLoader floors(cache);
    const eld::location::LocationLoader locations(cache);
    const eld::texture::TextureLoader textures(cache);
    const eld::npc::NpcLoader npcs(cache);
    const eld::animation::AnimationLoader animations(cache);
    const eld::animation::AnimationFrameTable animationFrames(animations);
    const eld::sequence::SequenceLoader sequences(cache, animationFrames);
    eld::model::ModelLoader meshes(cache);
    eld::render::ModelManager models;
    eld::render::TextureManager renderTextures;
    eld::graphics::TextureSystem textureSystem(textures, renderTextures);
    eld::graphics::ModelSystem modelSystem(meshes, textureSystem, models);

    auto world = flatWorld();
    eld::render::RenderScene scene;
    WorldScene view(floors, locations, meshes, textureSystem, modelSystem, models);
    view.buildLoadedRegions(world, Origin, scene);
    const auto scenerySlots = scene.objects.size();
    const auto sceneryResources = models.size();

    std::array visible{ConfirmedNpc{17, 3, NativeGoblin, Home, FacingDirection::South, false}};
    const auto present = [&](std::span<const NpcSwing> swings = {}) {
        view.presentNpcs(visible, swings, npcs, sequences, world, Origin, scene, 600);
    };
    present();
    REQUIRE(scene.objects.size() == scenerySlots + 1);
    const auto slot = scenerySlots;
    REQUIRE(scene.objects[slot].visible);
    const auto idle = scene.objects[slot].model;
    const auto resources = models.size();
    lookAtNpc(scene, models, scene.objects[slot]);
    const auto firstHit = findNpcPixel(view, scene, 17, 3);
    const auto anchor = view.npcViewportAnchor(scene, 17, 3);
    REQUIRE(anchor);
    CHECK(anchor->x > 62.0f);
    CHECK(anchor->x < 99.0f);
    CHECK(anchor->y == Catch::Approx(60.0f));
    CHECK_FALSE(view.npcViewportAnchor(scene, 17, 4));
    scene.camera.rotation.y = 3.14159265f;
    CHECK_FALSE(view.npcViewportAnchor(scene, 17, 3));
    scene.camera.rotation.y = 0.0f;

    SECTION("Foreground geometry blocks the NPC mesh hit")
    {
        eld::render::ModelResource cover;
        auto& mesh = cover.meshes.emplace_back();
        mesh.vertices.resize(4);
        mesh.vertices[0].position = {-2.f, -2.f, 0.f};
        mesh.vertices[1].position = {+2.f, -2.f, 0.f};
        mesh.vertices[2].position = {+2.f, +2.f, 0.f};
        mesh.vertices[3].position = {-2.f, +2.f, 0.f};
        mesh.indices = {0, 1, 2, 0, 2, 3};
        eld::render::OwnedModels coverOwner(models);
        scene.objects.push_back({
            coverOwner.create(std::move(cover)),
            {.position = scene.camera.position + eld::math::Vec3{0.f, 0.f, -2.f}},
        });
        CHECK_FALSE(view.pickTarget(scene, firstHit.x, firstHit.y));
        scene.objects.back().visible = false;
        REQUIRE(view.pickTarget(scene, firstHit.x, firstHit.y));
    }

    SECTION("Confirmed motion, attack pulses, death and respawn use the same scene slot")
    {
        using eld::app::oakwatch::melee::GoblinAttack;
        const std::array swing{NpcSwing{17, 3, 0x100000001ULL}};
        present(swing);
        const auto attackFirst = scene.objects[slot].model;
        CHECK(attackFirst != idle);

        eld::render::AnimationPlayer timing;
        timing.setSequence(sequences.resource(GoblinAttack));
        view.updateNpcs((timing.currentFrameDurationMilliseconds() + 1) / 1000.0f, world, Origin, scene);
        const auto attackNext = scene.objects[slot].model;
        CHECK(attackNext != attackFirst);
        present(swing);
        CHECK(scene.objects[slot].model == attackNext);
        view.updateNpcs(3.0f, world, Origin, scene);

        ++visible[0].tile.x;
        visible[0].facing = FacingDirection::East;
        present();
        CHECK(scene.objects[slot].transform.position.x == Catch::Approx(28.5f));
        view.updateNpcs(0.3f, world, Origin, scene);
        CHECK(scene.objects[slot].transform.position.x == Catch::Approx(29.0f));
        CHECK(scene.objects[slot].transform.rotation.y == Catch::Approx(1.5707963f));
        view.updateNpcs(0.3f, world, Origin, scene);
        CHECK(scene.objects[slot].transform.position.x == Catch::Approx(29.5f));

        visible[0].dying = true;
        present();
        REQUIRE(scene.objects[slot].visible);
        const auto death = scene.objects[slot].model;
        CHECK(death != idle);
        lookAtNpc(scene, models, scene.objects[slot]);
        CHECK(view.npcViewportAnchor(scene, 17, 3));
        for (int y = 48; y <= 72; y += 4) {
            for (int x = 72; x <= 88; x += 4) {
                const auto hit = view.pickTarget(scene, static_cast<float>(x), static_cast<float>(y));
                CHECK_FALSE((hit && std::holds_alternative<PickedNpc>(*hit)));
            }
        }
        view.updateNpcs(3.0f, world, Origin, scene);
        CHECK(scene.objects[slot].model != death);

        view.presentNpcs({}, {}, npcs, sequences, world, Origin, scene);
        CHECK_FALSE(scene.objects[slot].visible);
        CHECK_FALSE(view.npcViewportAnchor(scene, 17, 3));
        CHECK(models.size() == resources);
        visible[0] = {17, 4, NativeGoblin, Home, FacingDirection::South, false};
        present(swing); // An older generation's event cannot animate a respawn.
        REQUIRE(scene.objects.size() == scenerySlots + 1);
        CHECK(scene.objects[slot].model == idle);
        lookAtNpc(scene, models, scene.objects[slot]);
        findNpcPixel(view, scene, 17, 4);
        CHECK_FALSE(view.npcViewportAnchor(scene, 17, 3));
        CHECK(view.npcViewportAnchor(scene, 17, 4));
    }

    SECTION("Unsupported planes and unloaded regions hide NPCs from the scene")
    {
        visible[0].tile.plane = 1;
        present();
        CHECK_FALSE(view.npcViewportAnchor(scene, 17, 3));
        CHECK_FALSE(scene.objects[slot].visible);
        CHECK_FALSE(view.pickTarget(scene, firstHit.x, firstHit.y));
        visible[0].tile = Home;
        visible[0].tile.y += eld::world::World::RegionSize;
        present();
        CHECK_FALSE(scene.objects[slot].visible);
    }

    view.clearNpcs(scene);
    CHECK_FALSE(scene.objects[slot].visible);
    CHECK(models.size() == sceneryResources);
}

TEST_CASE("Southeast Varrock Copper coverage matches the pinned native placements")
{
    using namespace eld::app::starter;
    const auto* cachePath = std::getenv("ELDORIA_NPC_TEST_CACHE");
    if (!cachePath) {
        SKIP("Set ELDORIA_NPC_TEST_CACHE to the native cache");
    }
    const eld::cache::Cache cache(cachePath);
    const eld::map::MapLoader maps(cache);
    const eld::location::LocationLoader locations(cache);
    const auto region = eld::runtime::map::RegionProvider(maps, locations).load(13108);
    const auto nativeCopper = [](const auto& location) {
        return (location.id == 2090 || location.id == 2091) && location.tile.plane == 0 &&
            (location.shape == 10 || location.shape == 11);
    };
    REQUIRE(std::ranges::count_if(region.locations, nativeCopper) == CopperSites.size());
    for (const auto& site : CopperSites) {
        CHECK(std::ranges::count_if(region.locations, [&site, &nativeCopper](const auto& location) {
            return nativeCopper(location) && location.tile == site.anchor && location.id == site.readyLocation;
        }) == 1);
        CHECK(locations.contains(site.depletedLocation));
        CHECK(region.collision.blocked(site.anchor));
        const std::array approaches{
            TilePosition{site.anchor.x - 1, site.anchor.y, site.anchor.plane},
            TilePosition{site.anchor.x + 1, site.anchor.y, site.anchor.plane},
            TilePosition{site.anchor.x, site.anchor.y - 1, site.anchor.plane},
            TilePosition{site.anchor.x, site.anchor.y + 1, site.anchor.plane},
        };
        CHECK(std::ranges::any_of(approaches, [&region](const auto& tile) {
            return region.collision.contains(tile) && !region.collision.blocked(tile);
        }));
    }
    const TilePosition boulder{3277, 3366, 0};
    CHECK(std::ranges::count_if(region.locations, [&boulder](const auto& location) {
        return location.id == 445 && location.tile == boulder;
    }) == 1);
    CHECK_FALSE(std::ranges::any_of(CopperSites, [&boulder](const auto& site) {
        return site.anchor == boulder;
    }));
}

TEST_CASE("Native fire sampling follows its confirmed lifetime and effective plane")
{
    using eld::app::starter::FireLocation;
    using eld::app::starter::FireLocationSequence;
    using eld::client::VisibleFire;

    const auto* cachePath = std::getenv("ELDORIA_NPC_TEST_CACHE");
    if (!cachePath) {
        SKIP("Set ELDORIA_NPC_TEST_CACHE to the native cache");
    }

    const eld::cache::Cache cache(cachePath);
    const eld::floor::FloorLoader floors(cache);
    const eld::location::LocationLoader locations(cache);
    const eld::texture::TextureLoader textures(cache);
    const eld::animation::AnimationLoader animations(cache);
    const eld::animation::AnimationFrameTable animationFrames(animations);
    const eld::sequence::SequenceLoader sequences(cache, animationFrames);
    eld::model::ModelLoader meshes(cache);
    eld::render::ModelManager models;
    eld::render::TextureManager renderTextures;
    eld::graphics::TextureSystem textureSystem(textures, renderTextures);
    eld::graphics::ModelSystem modelSystem(meshes, textureSystem, models);
    eld::graphics::WoodcuttingPresentation frames(models);
    const auto& fire = locations.data(FireLocation);
    REQUIRE(fire.animationId == FireLocationSequence);
    REQUIRE(fire.models.size() == 1);
    const auto meshId = fire.models.front().id;
    const auto staticMesh = modelSystem.get(meshId);
    CHECK_FALSE(frames.prepareModelSequence(FireLocation, 65535, meshes.get(meshId),
                                            sequences, modelSystem));
    REQUIRE(frames.prepareModelSequence(FireLocation, FireLocationSequence, meshes.get(meshId),
                                        sequences, modelSystem));
    const auto sample = [&](std::uint32_t id, std::uint32_t start, std::uint32_t tick,
                            std::uint32_t withinTick) {
        return frames.sample(eld::graphics::ConfirmedChopPose{
            id, FireLocation, start, FacingDirection::South}, tick, 600, withinTick).value().model;
    };

    auto world = flatWorld(1);
    constexpr eld::world::TerrainOrigin RenderOrigin{3202, 3203};
    eld::render::RenderScene scene;
    WorldScene continuous(floors, locations, meshes, textureSystem, modelSystem, models);
    continuous.buildLoadedRegions(world, RenderOrigin, scene);
    const auto slot = scene.objects.size();
    const std::array burning{VisibleFire{50, Home}};
    const auto present = [&](std::span<const VisibleFire> fires) {
        continuous.presentFires(fires, FireLocation, world, RenderOrigin, scene);
    };

    present(burning);
    REQUIRE(scene.objects.size() == slot + 1);
    REQUIRE(scene.objects[slot].visible);
    CHECK(scene.objects[slot].model == staticMesh);
    CHECK(scene.objects[slot].transform.position.x == Catch::Approx(26.5f));
    CHECK(scene.objects[slot].transform.position.z == Catch::Approx(-31.5f));
    CHECK(scene.objects[slot].transform.position.y == Catch::Approx(0.0f));

    const auto first = sample(50, 214, 214, 0);
    const auto later = sample(50, 214, 215, 360);
    REQUIRE(first != later);
    const auto& firstMeshes = models.get(first).meshes;
    const auto& laterMeshes = models.get(later).meshes;
    REQUIRE(firstMeshes.size() == laterMeshes.size());
    bool deformed = false;
    for (std::size_t i = 0; i < firstMeshes.size(); ++i) {
        const auto& before = firstMeshes[i].vertices;
        const auto& after = laterMeshes[i].vertices;
        REQUIRE(before.size() == after.size());
        for (std::size_t vertex = 0; vertex < before.size(); ++vertex) {
            const auto a = before[vertex].position;
            const auto b = after[vertex].position;
            deformed |= a.x != b.x || a.y != b.y || a.z != b.z;
        }
    }
    CHECK(deformed);
    CHECK(sample(50, 214, 214, 360) == later);
    continuous.setFireFrame(50, 0, first, scene);
    present(burning);
    continuous.setFireFrame(50, 0, later, scene);
    REQUIRE(scene.objects.size() == slot + 1);
    CHECK(scene.objects[slot].model == later);

    eld::render::RenderScene lateScene;
    WorldScene late(floors, locations, meshes, textureSystem, modelSystem, models);
    late.buildLoadedRegions(world, RenderOrigin, lateScene);
    const auto lateSlot = lateScene.objects.size();
    late.presentFires(burning, FireLocation, world, RenderOrigin, lateScene);
    late.setFireFrame(50, 0, sample(50, 214, 215, 360), lateScene);
    REQUIRE(lateScene.objects.size() == lateSlot + 1);
    CHECK(lateScene.objects[lateSlot].model == scene.objects[slot].model);

    continuous.setFireFrame(50, 1, first, scene);
    CHECK(scene.objects[slot].model == later);
    auto otherPlane = Home;
    otherPlane.plane = 1;
    const std::array wrongPlane{VisibleFire{50, otherPlane}};
    present(wrongPlane);
    CHECK_FALSE(scene.objects[slot].visible);

    present(burning);
    REQUIRE(scene.objects[slot].visible);
    present({});
    CHECK_FALSE(scene.objects[slot].visible);
    continuous.setFireFrame(50, 0, later, scene);
    CHECK_FALSE(scene.objects[slot].visible);

    const std::array reignited{VisibleFire{51, Home}};
    present(reignited);
    continuous.setFireFrame(50, 0, later, scene);
    CHECK(scene.objects[slot].model == staticMesh);
    continuous.setFireFrame(51, 0, sample(51, 316, 316, 0), scene);
    REQUIRE(scene.objects.size() == slot + 1);
    CHECK(scene.objects[slot].model == first);

    const eld::runtime::map::WorldStreamingResult unloading{
        .unloaded = {eld::world::World::regionId({50, 50}).value()},
    };
    continuous.applyStreaming(world, unloading, RenderOrigin, scene, 0);
    CHECK_FALSE(scene.objects[slot].visible);
}

TEST_CASE("Confirmed chopping reaches player presentation with or without a skilling view")
{
    using namespace eld::protocol;
    using eld::app::oakwatch::BronzeAxe;
    using eld::client::confirmedPlayerWorkPose;

    const auto chopper = GENERATE(1u, 2u);
    const auto other = chopper == 1 ? 2u : 1u;
    GameplayTick tick;
    tick.owner.playerId = 1;
    tick.world.players = {{1, {3228, 3234, 0}, Facing::East}, {2, {3229, 3234, 0}, Facing::West}};
    tick.actors.entries = {{1, ActorPoseKind::Idle, {}}, {2, ActorPoseKind::Idle, {}}};
    tick.actors.entries[chopper - 1] = {chopper, ActorPoseKind::Chop, ChopPose{7, BronzeAxe, 102}};

    const auto standalone = confirmedPlayerWorkPose(tick, chopper);
    REQUIRE(standalone);
    CHECK(standalone->actionSequence == 7);
    CHECK(standalone->axeItem == BronzeAxe);
    CHECK(standalone->startTick == 102);
    CHECK(standalone->facing == (chopper == 1 ? FacingDirection::East : FacingDirection::West));

    tick.skilling.emplace().ownerId = tick.owner.playerId;
    if (GENERATE(false, true)) {
        tick.skilling->poses.push_back({other, WorkKind::Mine, 11,
            static_cast<std::uint32_t>(eld::app::starter::BronzePickaxe), 101});
    }
    const auto combined = confirmedPlayerWorkPose(tick, chopper);
    REQUIRE(combined);
    CHECK(combined->actionSequence == standalone->actionSequence);
    CHECK(combined->axeItem == standalone->axeItem);
    CHECK(combined->startTick == standalone->startTick);
    CHECK(combined->facing == standalone->facing);

    tick.actors.entries[chopper - 1] = {chopper, ActorPoseKind::Idle, {}};
    CHECK_FALSE(confirmedPlayerWorkPose(tick, chopper));
}

TEST_CASE("Confirmed mining and ignition poses sample the native worn tool on the server clock")
{
    using namespace eld::app::starter;
    const auto* cachePath = std::getenv("ELDORIA_NPC_TEST_CACHE");
    if (!cachePath) {
        SKIP("Set ELDORIA_NPC_TEST_CACHE to the native cache");
    }

    const eld::cache::Cache cache(cachePath);
    const eld::identity_kit::IdentityKitLoader kits(cache);
    const eld::item::ItemLoader items(cache);
    const eld::texture::TextureLoader textures(cache);
    const eld::animation::AnimationLoader animations(cache);
    const eld::animation::AnimationFrameTable animationFrames(animations);
    const eld::sequence::SequenceLoader sequences(cache, animationFrames);
    eld::model::ModelLoader meshes(cache);
    eld::render::ModelManager models;
    eld::render::TextureManager renderTextures;
    eld::graphics::TextureSystem textureSystem(textures, renderTextures);
    eld::graphics::ModelSystem modelSystem(meshes, textureSystem, models);
    eld::graphics::WoodcuttingPresentation frames(models);
    const auto body = eld::client::PlayerAppearanceBuilder{}.buildDefaultMale(kits, meshes);
    REQUIRE(body);
    const auto tool = GENERATE(BronzePickaxe, Tinderbox);
    const auto item = static_cast<std::uint16_t>(tool);
    const auto sequence = tool == BronzePickaxe ? BronzeMiningSequence : LightLogSequence;
    REQUIRE(frames.prepareSequence(item, items.data(item), sequence, *body, meshes, sequences, modelSystem));

    using namespace eld::protocol;
    GameplayTick tick;
    tick.owner.playerId = 1;
    tick.world.players = {{1, {3228, 3234, 0}, Facing::East}};
    tick.actors.entries = {{1, ActorPoseKind::Idle, {}}};
    tick.skilling.emplace().ownerId = 1;
    const auto kind = tool == BronzePickaxe ? WorkKind::Mine : WorkKind::LightLog;
    tick.skilling->poses = {{1, kind, 20, item, 100}};
    const auto pose = eld::client::confirmedPlayerWorkPose(tick, 1);
    REQUIRE(pose);
    const auto initial = frames.sample(pose, 100, 600);
    REQUIRE(initial);
    CHECK(initial->facing == FacingDirection::East);
    eld::render::AnimationPlayer timeline;
    timeline.setSequence(sequences.resource(sequence));
    CHECK_FALSE(models.get(initial->model).meshes.empty());
    const auto following = frames.sample(pose, 100, 600, timeline.currentFrameDurationMilliseconds());
    REQUIRE(following);
    CHECK(following->model != initial->model);

    const auto continued = frames.sample(pose, 101, 600, 100);
    auto late = pose;
    REQUIRE(continued);
    CHECK(frames.sample(late, 101, 600, 100)->model == continued->model);
    CHECK_FALSE(frames.sample(std::nullopt, 102, 600));
}
