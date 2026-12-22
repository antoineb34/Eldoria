#include <stdexcept>

#include <catch2/catch_test_macros.hpp>

#include "CombatFixture.h"

namespace
{
    using namespace eld::game;
    using namespace eld::game::test;
    using eld::world::TilePosition;
}

TEST_CASE("NPC spawns separate definition, world identity, and life generation")
{
    auto content = goblinContent();
    content.npcSpawns.push_back({Goblin, {12, 10, 0}, eld::world::FacingDirection::NorthEast});
    auto spatial = spatialWorld(content);
    GameWorld world(std::move(spatial), {{5, 5, 0}}, 1, std::move(content));
    REQUIRE(world.npcs().size() == 2);
    const auto& first = world.npcs().begin()->second;
    const auto& second = world.npcs().rbegin()->second;
    CHECK(first.definition == second.definition);
    CHECK(first.ref.id != second.ref.id);
    CHECK(first.ref.generation == 1);
    CHECK(second.ref.generation == 1);
    CHECK(first.phase == LifePhase::Alive);
    CHECK(first.health.current == 5);
    CHECK(first.health.maximum == 5);
    CHECK(first.position == TilePosition{10, 10, 0});
    CHECK(second.position == TilePosition{12, 10, 0});
    CHECK(first.facing == eld::world::FacingDirection::South);
    CHECK(second.facing == eld::world::FacingDirection::NorthEast);
}

TEST_CASE("NPC wandering uses the effective plane, world clipping, and authored bounds")
{
    auto content = goblinContent();
    auto& definition = content.npcDefinitions.front();
    definition.wanderRadius = 1;
    definition.wanderTicks = 2;
    auto spatial = spatialWorld(content);
    auto& collision = spatial.regionAt({10, 10, 0})->collision;
    for (const auto& tile : {TilePosition{10, 11, 0}, TilePosition{10, 9, 0}, TilePosition{9, 10, 0},
                            TilePosition{11, 11, 0}, TilePosition{11, 9, 0}}) {
        collision.blockTile(tile);
    }
    GameWorld world(std::move(spatial), {{5, 5, 0}}, 1, std::move(content),
        [](std::uint32_t) { return 0; });
    const auto& npc = world.npcs().begin()->second;
    world.advanceTick();
    CHECK(npc.position == TilePosition{10, 10, 0});
    world.advanceTick();
    REQUIRE(npc.position == TilePosition{11, 10, 0});
    CHECK(npc.facing == eld::world::FacingDirection::East);
    const auto ref = npc.ref;
    world.advanceTick();
    world.advanceTick();
    CHECK(npc.position == TilePosition{10, 10, 0});
    CHECK(npc.ref == ref);
}

TEST_CASE("NPC content rejects an unknown type or blocked home")
{
    auto content = goblinContent();
    auto spatial = spatialWorld(content);
    SECTION("unknown definition") {
        content.npcSpawns[0].definition = NpcDefinitionId{2};
    }
    SECTION("blocked home") {
        spatial.regionAt({10, 10, 0})->collision.blockTile({10, 10, 0});
    }
    SECTION("duplicates a live NPC home") {
        content.npcSpawns.push_back(content.npcSpawns.front());
    }
    CHECK_THROWS_AS(GameWorld(std::move(spatial), {{5, 5, 0}}, 1, std::move(content)),
        std::invalid_argument);
}

TEST_CASE("A leash search can take a longer route inside its bounds")
{
    const auto content = meleeContent();
    auto spatial = spatialWorld(content);
    auto& collision = spatial.regionAt({2, 2, 0})->collision;
    for (const auto tile : {TilePosition{3, 2, 0}, TilePosition{2, 3, 0}, TilePosition{3, 3, 0}}) {
        collision.blockTile(tile);
    }
    const eld::world::Pathfinder pathfinder;
    const auto unrestricted = pathfinder.findPath(spatial, {2, 2, 0}, {4, 2, 0});
    const auto bounded = pathfinder.findPath(spatial, {2, 2, 0}, {4, 2, 0},
        eld::world::PathBounds{1, 2, 5, 5});
    REQUIRE(unrestricted.status == eld::world::PathStatus::Success);
    REQUIRE(bounded.status == eld::world::PathStatus::Success);
    CHECK(unrestricted.steps < bounded.steps);
    CHECK(std::ranges::all_of(bounded.tiles, [](const auto& tile) { return tile.y >= 2; }));
}
