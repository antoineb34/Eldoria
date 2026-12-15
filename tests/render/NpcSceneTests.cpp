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
#include "animation/FrameStore.h"
#include "npc/NpcStore.h"
#include "world/region/RegionLoader.h"
#include "graphics/animation/AnimationPlayer.h"
#include "graphics/animation/ModelAnimator.h"
#include "sequence/SequenceStore.h"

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
    eld::world::Region::Terrains terrains;
    for (int x = 0; x < eld::world::Terrain::Size; ++x) {
        for (int y = 0; y < eld::world::Terrain::Size; ++y) {
            terrains[0].tile({x, y}).surface.underlay = underlay;
        }
    }
    eld::world::World world;
    world.insertRegion({eld::world::World::regionId({50, 50}).value(), std::move(terrains)});
    return world;
}

void lookAtNpc(eld::render::RenderScene& scene,
               const eld::render::RenderObject& npc)
{
    const auto& bounds = npc.model->bounds;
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

TEST_CASE("Animation states share one definition and select frames independently", "[animation]")
{
    using eld::animation::AnimationData;
    using eld::graphics::AnimationPlayer;
    using eld::world::AnimationLoop;
    using eld::world::AnimationState;

    const auto first = std::make_shared<const eld::animation::FrameData>(eld::animation::FrameData{.id = 7});
    const auto second = std::make_shared<const eld::animation::FrameData>(eld::animation::FrameData{.id = 9});
    const auto last = std::make_shared<const eld::animation::FrameData>(eld::animation::FrameData{.id = 11});
    const auto definition = std::make_shared<const AnimationData>(AnimationData{
        .data = {.frameStep = 2},
        .frames = {{{first, {}}, {}, 20}, {{second, {}}, {}, 60}, {{last, {}}, {}, 120}}
    });
    AnimationState actor{.definition = definition};
    AnimationState other{.definition = definition, .loop = AnimationLoop::Once};

    REQUIRE(actor.definition.get() == other.definition.get());
    REQUIRE(AnimationPlayer::currentFrame(actor)->frame == first);
    CHECK_FALSE(AnimationPlayer::advance(actor, 19));
    CHECK(AnimationPlayer::advance(actor, 1));
    CHECK(AnimationPlayer::currentFrame(actor)->frame == second);
    CHECK(AnimationPlayer::currentFrame(other)->frame == first);
    CHECK_FALSE(AnimationPlayer::advance(actor, 39));
    CHECK(AnimationPlayer::advance(actor, 1));
    CHECK(AnimationPlayer::currentFrame(actor)->frame == last);
    CHECK(AnimationPlayer::advance(actor, 60));
    CHECK(AnimationPlayer::currentFrame(actor)->frame == second);
    CHECK(AnimationPlayer::advance(actor, 201));
    CHECK(AnimationPlayer::currentFrame(actor)->frame == second);
    CHECK(AnimationPlayer::sample(*definition, 120, AnimationLoop::Full).index == 0);

    CHECK(AnimationPlayer::advance(other, 119));
    CHECK(other.playing);
    CHECK(AnimationPlayer::currentFrame(other)->frame == last);
    CHECK_FALSE(AnimationPlayer::advance(other, 1));
    CHECK_FALSE(other.playing);
    CHECK(AnimationPlayer::currentFrame(other)->frame == last);
    CHECK(AnimationPlayer::sample(*definition, 120, AnimationLoop::Once).completed);
    CHECK(AnimationPlayer::stepBackward(other));
    CHECK(AnimationPlayer::currentFrame(other)->frame == second);
    AnimationPlayer::seek(other, 0);
    CHECK(AnimationPlayer::stepBackward(other));
    CHECK(AnimationPlayer::currentFrame(other)->frame == last);
    CHECK(actor.playing);
}

TEST_CASE("Model animation groups move skinned vertices and clamp skinned face alpha", "[animation]")
{
    using eld::animation::TransformType;
    const std::array skeleton{
        eld::animation::SkeletonSlot{TransformType::Translate, {3}},
        eld::animation::SkeletonSlot{TransformType::Alpha, {5}},
        eld::animation::SkeletonSlot{TransformType::Alpha, {6}},
    };
    const auto data = std::make_shared<const eld::animation::FrameData>(eld::animation::FrameData{
        .transforms = {{0, 2, -3, 4}, {1, 5, 0, 0}, {2, -4, 0, 0}}
    });
    eld::model::ModelData mesh;
    mesh.vertices = {{.skin = 3}, {.x = 1, .skin = 2}, {.x = 2, .skin = 3}};
    mesh.faces = {{.alpha = 235, .skin = 5}, {.alpha = 5, .skin = 6}, {.alpha = 100, .skin = 7}};

    const auto result = eld::graphics::ModelAnimator{}.apply(mesh, {data, skeleton});
    CHECK(result.stats.translatedVertices == 2);
    CHECK(result.stats.alphaFaces == 2);
    CHECK(result.mesh.vertices[0].x == 2);
    CHECK(result.mesh.vertices[0].y == -3);
    CHECK(result.mesh.vertices[0].z == 4);
    CHECK(result.mesh.vertices[1].x == 1);
    CHECK(result.mesh.vertices[2].x == 4);
    CHECK(result.mesh.faces[0].alpha == 255);
    CHECK(result.mesh.faces[1].alpha == 0);
    CHECK(result.mesh.faces[2].alpha == 100);
    CHECK(mesh.faces[0].alpha == 235);
    CHECK(mesh.vertices[0].x == 0);
}

TEST_CASE("Live NPCs retain shared native definitions with independent movement and animation", "[shared-definitions]")
{
    const auto* cachePath = std::getenv("ELDORIA_NPC_TEST_CACHE");
    if (!cachePath) {
        SKIP("Set ELDORIA_NPC_TEST_CACHE to the native cache");
    }
    const eld::cache::Cache cache(cachePath);
    const eld::floor::FloorStore floors(cache);
    const eld::texture::TextureStore textures(cache);
    const eld::animation::FrameStore frameStore(cache);
    const eld::sequence::SequenceStore sequences(cache, frameStore);
    const eld::model::ModelStore models(cache);
    eld::render::TextureManager renderTextures;
    eld::graphics::TextureSystem textureSystem(textures, renderTextures);
    eld::graphics::ModelLibrary modelLibrary(models, textureSystem);

    const auto world = flatWorld();
    eld::render::RenderScene scene;
    WorldScene view(floors, models, textureSystem, modelLibrary);
    view.buildLoadedRegions(world, Origin, scene);
    const auto firstSlot = scene.objects.size();

    std::weak_ptr<const eld::npc::NpcData> definition;
    std::array visible{
        ConfirmedNpc{17, 1, NativeGoblin, Home, FacingDirection::South, false, {}, {}},
        ConfirmedNpc{18, 1, NativeGoblin, {Home.x + 2, Home.y, Home.plane}, FacingDirection::South, false, {}, {}},
    };
    {
        const eld::npc::NpcStore store(cache);
        visible[0].definition = store.data(NativeGoblin);
        visible[1].definition = store.find(NativeGoblin);
        definition = visible[0].definition;
        view.presentNpcs(visible, {}, sequences, world, Origin, scene);
    }
    for (auto& npc : visible) {
        npc.definition.reset();
    }

    REQUIRE(scene.objects.size() == firstSlot + 2);
    REQUIRE_FALSE(definition.expired());
    CHECK(view.npcDefinition(17, 1) == definition.lock());
    CHECK(view.npcDefinition(18, 1) == definition.lock());
    const auto firstStart = scene.objects[firstSlot].transform.position.x;
    const auto secondStart = scene.objects[firstSlot + 1].transform.position.x;
    ++visible[0].tile.x;
    visible[0].definition = view.npcDefinition(17, 1);
    visible[1].definition = view.npcDefinition(18, 1);
    view.presentNpcs(visible, {}, sequences, world, Origin, scene);
    view.updateNpcs(0.3f, world, Origin, scene);
    CHECK(scene.objects[firstSlot].transform.position.x == Catch::Approx(firstStart + 0.5f));
    CHECK(scene.objects[firstSlot + 1].transform.position.x == secondStart);
    CHECK(scene.objects[firstSlot].model != scene.objects[firstSlot + 1].model);

    const auto attack = sequences.animation(eld::app::oakwatch::melee::GoblinAttack);
    const std::array firstSwing{NpcSwing{17, 1, 1}};
    view.presentNpcs(visible, firstSwing, sequences, world, Origin, scene);
    const auto opening = scene.objects[firstSlot].model;
    view.updateNpcs((attack->frameStart(1) + 1) / 1000.0f, world, Origin, scene);
    const std::array secondSwing{NpcSwing{18, 1, 1}};
    view.presentNpcs(visible, secondSwing, sequences, world, Origin, scene);
    CHECK(scene.objects[firstSlot + 1].model == opening);
    CHECK(scene.objects[firstSlot].model != opening);

    visible[0].definition.reset();
    visible[1].definition.reset();
    view.clearNpcs(scene);
    CHECK(definition.expired());
}

TEST_CASE("Local scene picks native live NPCs and retires exact generations")
{
    const auto* cachePath = std::getenv("ELDORIA_NPC_TEST_CACHE");
    if (!cachePath) {
        SKIP("Set ELDORIA_NPC_TEST_CACHE to the native cache");
    }

    const eld::cache::Cache cache(cachePath);
    const eld::floor::FloorStore floors(cache);
    const eld::texture::TextureStore textures(cache);
    const eld::npc::NpcStore npcs(cache);
    const eld::animation::FrameStore frameStore(cache);
    const eld::sequence::SequenceStore sequences(cache, frameStore);
    eld::model::ModelStore meshes(cache);
    eld::render::TextureManager renderTextures;
    eld::graphics::TextureSystem textureSystem(textures, renderTextures);
    eld::graphics::ModelLibrary modelLibrary(meshes, textureSystem);

    auto world = flatWorld();
    eld::render::RenderScene scene;
    WorldScene view(floors, meshes, textureSystem, modelLibrary);
    view.buildLoadedRegions(world, Origin, scene);
    const auto scenerySlots = scene.objects.size();

    std::array visible{ConfirmedNpc{17, 3, NativeGoblin, Home, FacingDirection::South, false, npcs.data(NativeGoblin), {}}};
    const auto present = [&](std::span<const NpcSwing> swings = {}) {
        view.presentNpcs(visible, swings, sequences, world, Origin, scene, 600);
    };
    present();
    REQUIRE(scene.objects.size() == scenerySlots + 1);
    const auto slot = scenerySlots;
    REQUIRE(scene.objects[slot].visible);
    const std::weak_ptr<const eld::render::Model> idle = scene.objects[slot].model;
    REQUIRE_FALSE(idle.expired());
    lookAtNpc(scene, scene.objects[slot]);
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
        eld::render::Model cover;
        auto& mesh = cover.meshes.emplace_back();
        mesh.vertices.resize(4);
        mesh.vertices[0].position = {-2.f, -2.f, 0.f};
        mesh.vertices[1].position = {+2.f, -2.f, 0.f};
        mesh.vertices[2].position = {+2.f, +2.f, 0.f};
        mesh.vertices[3].position = {-2.f, +2.f, 0.f};
        mesh.indices = {0, 1, 2, 0, 2, 3};
        scene.objects.push_back({
            eld::render::Model::create(std::move(cover)),
            {.position = scene.camera.position + eld::math::Vec3{0.f, 0.f, -2.f}},
        });
        CHECK_FALSE(view.pickTarget(scene, firstHit.x, firstHit.y));
        scene.objects.pop_back();
        REQUIRE(view.pickTarget(scene, firstHit.x, firstHit.y));
    }

    SECTION("Confirmed motion, attack pulses, death and respawn use the same scene slot")
    {
        using eld::app::oakwatch::melee::GoblinAttack;
        const std::array swing{NpcSwing{17, 3, 0x100000001ULL}};
        present(swing);
        const auto attackFirst = scene.objects[slot].model;
        CHECK(attackFirst != idle.lock());

        const auto definition = sequences.animation(GoblinAttack);
        view.updateNpcs((definition->frameStart(1) + 1) / 1000.0f, world, Origin, scene);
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
        CHECK(death != idle.lock());
        lookAtNpc(scene, scene.objects[slot]);
        CHECK(view.npcViewportAnchor(scene, 17, 3));
        for (int y = 48; y <= 72; y += 4) {
            for (int x = 72; x <= 88; x += 4) {
                const auto hit = view.pickTarget(scene, static_cast<float>(x), static_cast<float>(y));
                CHECK_FALSE((hit && std::holds_alternative<PickedNpc>(*hit)));
            }
        }
        view.updateNpcs(3.0f, world, Origin, scene);
        CHECK(scene.objects[slot].model != death);

        view.presentNpcs({}, {}, sequences, world, Origin, scene);
        CHECK_FALSE(scene.objects[slot].visible);
        CHECK_FALSE(view.npcViewportAnchor(scene, 17, 3));
        CHECK_FALSE(scene.objects[slot].model);
        CHECK_FALSE(idle.expired());
        visible[0] = {17, 4, NativeGoblin, Home, FacingDirection::South, false, npcs.data(NativeGoblin), {}};
        present(swing); // An older generation's event cannot animate a respawn.
        REQUIRE(scene.objects.size() == scenerySlots + 1);
        CHECK(scene.objects[slot].model == idle.lock());
        lookAtNpc(scene, scene.objects[slot]);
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
    CHECK_FALSE(scene.objects[slot].model);
    CHECK(idle.expired());
}

TEST_CASE("Southeast Varrock Copper coverage matches the pinned native placements")
{
    using namespace eld::app::starter;
    const auto* cachePath = std::getenv("ELDORIA_NPC_TEST_CACHE");
    if (!cachePath) {
        SKIP("Set ELDORIA_NPC_TEST_CACHE to the native cache");
    }
    const eld::cache::Cache cache(cachePath);
    const eld::region::RegionStore maps(cache);
    const eld::location::LocationStore locations(cache);
    const auto region = eld::world::RegionLoader(maps, locations).load(maps.read(13108));
    const auto nativeCopper = [](const auto& location) {
        return (location.id == 2090 || location.id == 2091) && location.tile.plane == 0 &&
            (location.shape == 10 || location.shape == 11);
    };
    REQUIRE(std::ranges::count_if(region.locations(), nativeCopper) == CopperSites.size());
    for (const auto& site : CopperSites) {
        CHECK(std::ranges::count_if(region.locations(), [&site, &nativeCopper](const auto& location) {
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
    CHECK(std::ranges::count_if(region.locations(), [&boulder](const auto& location) {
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
    const eld::floor::FloorStore floors(cache);
    const eld::location::LocationStore locations(cache);
    const eld::texture::TextureStore textures(cache);
    const eld::animation::FrameStore frameStore(cache);
    const eld::sequence::SequenceStore sequences(cache, frameStore);
    eld::model::ModelStore meshes(cache);
    eld::render::TextureManager renderTextures;
    eld::graphics::TextureSystem textureSystem(textures, renderTextures);
    eld::graphics::ModelLibrary modelLibrary(meshes, textureSystem);
    eld::graphics::WoodcuttingPresentation frames;
    const auto fireDefinition = locations.data(FireLocation);
    const auto& fire = *fireDefinition;
    REQUIRE(fire.animationId == FireLocationSequence);
    REQUIRE(fire.models.size() == 1);
    const auto meshId = fire.models.front().id;
    const auto staticMesh = modelLibrary.get(meshId);
    CHECK_FALSE(frames.prepareModelSequence(FireLocation, 65535, meshes.get(meshId),
                                            sequences, modelLibrary));
    REQUIRE(frames.prepareModelSequence(FireLocation, FireLocationSequence, meshes.get(meshId),
                                        sequences, modelLibrary));
    const auto sample = [&](std::uint32_t id, std::uint32_t start, std::uint32_t tick,
                            std::uint32_t withinTick) {
        return frames.sample(eld::graphics::ConfirmedChopPose{
            id, FireLocation, start, FacingDirection::South}, tick, 600, withinTick).value().model;
    };

    auto world = flatWorld(1);
    constexpr eld::world::TerrainOrigin RenderOrigin{3202, 3203};
    eld::render::RenderScene scene;
    WorldScene continuous(floors, meshes, textureSystem, modelLibrary);
    continuous.buildLoadedRegions(world, RenderOrigin, scene);
    const auto slot = scene.objects.size();
    const std::array burning{VisibleFire{50, Home}};
    const auto present = [&](std::span<const VisibleFire> fires) {
        continuous.presentFires(fires, fireDefinition, world, RenderOrigin, scene);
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
    const auto& firstMeshes = first->meshes;
    const auto& laterMeshes = later->meshes;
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
    WorldScene late(floors, meshes, textureSystem, modelLibrary);
    late.buildLoadedRegions(world, RenderOrigin, lateScene);
    const auto lateSlot = lateScene.objects.size();
    late.presentFires(burning, fireDefinition, world, RenderOrigin, lateScene);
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
    const eld::identity_kit::IdentityKitStore kits(cache);
    const eld::item::ItemStore items(cache);
    const eld::texture::TextureStore textures(cache);
    const eld::animation::FrameStore frameStore(cache);
    const eld::sequence::SequenceStore sequences(cache, frameStore);
    eld::model::ModelStore meshes(cache);
    eld::render::TextureManager renderTextures;
    eld::graphics::TextureSystem textureSystem(textures, renderTextures);
    eld::graphics::ModelLibrary modelLibrary(meshes, textureSystem);
    eld::graphics::WoodcuttingPresentation frames;
    const auto body = eld::client::PlayerAppearanceBuilder{}.buildDefaultMale(kits, meshes);
    REQUIRE(body);
    const auto tool = GENERATE(BronzePickaxe, Tinderbox);
    const auto item = static_cast<std::uint16_t>(tool);
    const auto sequence = tool == BronzePickaxe ? BronzeMiningSequence : LightLogSequence;
    REQUIRE(frames.prepareSequence(item, items.data(item), sequence, *body, meshes, sequences, modelLibrary));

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
    const auto definition = sequences.animation(sequence);
    CHECK_FALSE(initial->model->meshes.empty());
    const auto following = frames.sample(pose, 100, 600, definition->frameStart(1));
    REQUIRE(following);
    CHECK(following->model != initial->model);

    const auto continued = frames.sample(pose, 101, 600, 100);
    auto late = pose;
    REQUIRE(continued);
    CHECK(frames.sample(late, 101, 600, 100)->model == continued->model);
    CHECK_FALSE(frames.sample(std::nullopt, 102, 600));
}
