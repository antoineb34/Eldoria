#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "app/ServerWorld.h"
#include "app/GameplayContentLoader.h"
#include "apps/content/ContentJson.h"

#include <utility>

namespace
{
    using namespace eld;
    using elserver::makePlaytestWorld;
    using elserver::playtestSpawnNearNpc;
    using Catch::Matchers::ContainsSubstring;

    constexpr world::TilePosition home{3240, 3232, 0};
    constexpr world::TilePosition beside{3241, 3232, 0};
    constexpr world::TilePosition safe{3231, 3232, 0};

    world::World playtestRegions()
    {
        world::World regions;
        world::Region region(*world::World::regionId(world::World::regionCoordAt(home)));
        region.collision.blockTile({3240, 3233, 0});
        regions.insertRegion(std::move(region));
        return regions;
    }

    app::content::ProjectContent playtestProject()
    {
        app::content::ProjectContent project;
        project.playerSpawns = {beside, safe};
        project.melee = app::content::MeleeAppearance{};
        return project;
    }

    game::GameplayContent playtestRules()
    {
        game::GameplayContent rules;
        game::NpcDefinition guardian;
        guardian.id = game::NpcDefinitionId{2};
        guardian.leashRadius = 8;
        rules.npcDefinitions.push_back(guardian);
        rules.npcSpawns.push_back({guardian.id, home, world::FacingDirection::East});
        rules.playerDeath.respawn = safe;
        return rules;
    }
}

TEST_CASE("Each playtest admits one player on its exact tile and plane with its own simulation")
{
    const auto project = playtestProject();
    const auto rules = playtestRules();
    const world::TilePosition upstairs{home.x, home.y, 1};
    auto first = makePlaytestWorld(playtestRegions(), rules, project, beside);
    auto second = makePlaytestWorld(playtestRegions(), rules, project, upstairs);
    const auto player = first.join();
    const auto other = second.join();
    REQUIRE(player);
    REQUIRE(other);
    CHECK_FALSE(first.join());
    CHECK(first.players().at(*player).position == beside);
    CHECK(second.players().at(*other).position == upstairs);
    REQUIRE(first.npcs().size() == 1);
    CHECK(first.npcs().begin()->second.facing == world::FacingDirection::East);
    first.advanceTick();
    CHECK(first.tick() == 1);
    CHECK(second.tick() == 0);
    CHECK(project.playerSpawns.size() == 2);
    CHECK(rules.playerDeath.respawn == safe);
}

TEST_CASE("Play Here refuses blocked, missing, out-of-bounds and NPC-occupied tiles without falling back")
{
    const auto project = playtestProject();
    auto rules = playtestRules();
    CHECK_THROWS_WITH(makePlaytestWorld(playtestRegions(), rules, project, home),
                      ContainsSubstring("occupied by gameplay NPC 2"));
    CHECK_THROWS_WITH(makePlaytestWorld(playtestRegions(), rules, project, {3240, 3233, 0}),
                      ContainsSubstring("blocked"));
    CHECK_THROWS_WITH(makePlaytestWorld(playtestRegions(), rules, project, {4100, 3233, 0}),
                      ContainsSubstring("unloaded"));
    CHECK_THROWS_WITH(makePlaytestWorld(playtestRegions(), rules, project, {3240, 3233, 4}),
                      ContainsSubstring("plane 4"));
    rules.npcSpawns.front().home = {4100, 3232, 0};
    CHECK_THROWS_WITH(makePlaytestWorld(playtestRegions(), rules, project, beside),
                      ContainsSubstring("unloaded home for gameplay NPC 2"));
}

TEST_CASE("Playtest distinguishes a start beside an NPC from a protected death respawn")
{
    auto project = playtestProject();
    auto rules = playtestRules();
    rules.playerDeath.respawn = world::TilePosition{3232, 3232, 0};
    CHECK_THROWS_WITH(makePlaytestWorld(playtestRegions(), rules, project, beside),
                      ContainsSubstring("(3232, 3232, plane 0)") && ContainsSubstring("leash of gameplay NPC 2"));
    rules.playerDeath.respawn.reset();
    auto world = makePlaytestWorld(playtestRegions(), rules, project, beside);
    const auto player = world.join();
    REQUIRE(player);
    CHECK(world.players().at(*player).position == beside);
    CHECK_FALSE(rules.playerDeath.respawn);
    project.playerSpawns = {beside};
    CHECK_THROWS_WITH(makePlaytestWorld(playtestRegions(), rules, project, beside),
                      ContainsSubstring("leash of gameplay NPC 2"));
}

TEST_CASE("Playtest requires melee presentation only when NPCs are spawned")
{
    auto project = playtestProject();
    project.melee.reset();
    CHECK_THROWS_WITH(makePlaytestWorld(playtestRegions(), playtestRules(), project, beside),
                      ContainsSubstring("melee presentation"));
    CHECK_NOTHROW(makePlaytestWorld(playtestRegions(), {}, project, beside));
}

TEST_CASE("Play near a gameplay definition skips blocked tiles, walls and other NPC homes")
{
    auto regions = playtestRegions();
    auto rules = playtestRules();
    CHECK(playtestSpawnNearNpc(regions, rules, 2) == beside);
    auto& collision = regions.regionAt(home)->collision;
    collision.blockEdge(home, 1, 0);
    rules.npcSpawns.push_back({game::NpcDefinitionId{1}, {3240, 3231, 0}});
    CHECK(playtestSpawnNearNpc(regions, rules, 2) == world::TilePosition{3239, 3232, 0});
    collision.blockTile({3239, 3232, 0});
    CHECK_THROWS_WITH(playtestSpawnNearNpc(regions, rules, 2), ContainsSubstring("No free reachable tile"));
    // A native ID cannot select a gameplay definition. Unplaced bindings must not fall back to Lumbridge.
    CHECK_THROWS_WITH(playtestSpawnNearNpc(regions, rules, 2266), ContainsSubstring("No spawn for gameplay NPC 2266"));
    rules.npcSpawns.clear();
    CHECK_THROWS_WITH(playtestSpawnNearNpc(regions, rules, 2), ContainsSubstring("working=true"));
}

TEST_CASE("Play near a repeated NPC chooses the first accessible home and keeps its effective plane")
{
    auto regions = playtestRegions();
    auto rules = playtestRules();
    rules.npcSpawns.push_back({game::NpcDefinitionId{2}, {3240, 3232, 1}});
    CHECK(playtestSpawnNearNpc(regions, rules, 2) == beside);
    auto& collision = regions.regionAt(home)->collision;
    collision.blockTile(beside);
    collision.blockEdge(home, 0, -1);
    collision.blockEdge(home, -1, 0);
    const auto chosen = playtestSpawnNearNpc(regions, rules, 2);
    CHECK(chosen == world::TilePosition{3240, 3233, 1});
    auto server = makePlaytestWorld(regions, rules, playtestProject(), chosen);
    const auto actor = server.join();
    REQUIRE(actor);
    CHECK(server.players().at(*actor).position == chosen);
    rules.playerDeath.respawn = world::TilePosition{3232, 3232, 0};
    CHECK_THROWS_WITH(makePlaytestWorld(std::move(regions), rules, playtestProject(), chosen),
                      ContainsSubstring("leash of gameplay NPC 2"));
}

TEST_CASE("A playtest can start across a region seam only when that side is loaded and open")
{
    auto regions = playtestRegions();
    auto rules = playtestRules();
    const world::TilePosition seam{3263, 3232, 0};
    const world::TilePosition east{3264, 3232, 0};
    rules.npcSpawns.front().home = seam;
    regions.regionAt(seam)->collision.blockTile({3263, 3233, 0});
    const world::TilePosition south{3263, 3231, 0};
    CHECK(playtestSpawnNearNpc(regions, rules, 2) == south);
    regions.insertRegion(world::Region(*world::World::regionId(world::World::regionCoordAt(east))));
    CHECK(playtestSpawnNearNpc(regions, rules, 2) == east);
    regions.regionAt(east)->collision.blockEdge(east, -1, 0);
    CHECK(playtestSpawnNearNpc(regions, rules, 2) == south);
}

TEST_CASE("Playtest combines the authored guardian with the stock melee profile without changing the manifest")
{
    auto project = app::content::load(app::content::defaultDirectory(), "eldoria", "melee");
    // This synthetic region exercises gameplay without the native scenery fixture.
    project.placements.clear();
    project.npcs.push_back({2, 2266, 2197, 2198, 2199});
    const auto original = app::content::readJson(project.gameplay);
    auto pinned = original;
    pinned["npcs"].push_back({{"id", 2}, {"health", 150}, {"leash", 8}, {"attack_ticks", 4}});
    pinned["npc_spawns"].push_back({{"npc", 2}, {"tile", {3241, 3232, 0}}, {"facing", 2}});
    auto regions = playtestRegions();
    auto rules = elserver::loadGameplayContent(project, regions, pinned);
    REQUIRE(rules.npcSpawns.size() == 2);
    CHECK(rules.npcDefinitions.back().attackTicks == 8);
    const auto chosen = playtestSpawnNearNpc(regions, rules, 2);
    REQUIRE(chosen == world::TilePosition{3241, 3233, 0});
    auto simulation = makePlaytestWorld(std::move(regions), std::move(rules), project, chosen);
    REQUIRE(simulation.npcs().size() == 2);
    CHECK(simulation.npcs().rbegin()->second.health.current == 150);
    const auto joined = simulation.join();
    REQUIRE(joined);
    const auto& player = simulation.players().at(*joined);
    CHECK(player.position == chosen);
    const auto guardian = simulation.npcs().rbegin()->second.ref;
    simulation.advanceTick({
        {*joined, game::EquipCommand{1, 1, player.inventory.revision(), player.equipment.revision()}},
        {*joined, game::AttackNpcCommand{2, guardian}}
    });
    REQUIRE_FALSE(simulation.combatEvents().empty());
    const auto& swing = std::get<game::MeleeSwing>(simulation.combatEvents().front());
    CHECK(swing.target == game::ActorRef{guardian});
    CHECK(swing.weapon == game::ItemId{5});
    CHECK(player.position == chosen);
    CHECK(app::content::readJson(project.gameplay) == original);
}
