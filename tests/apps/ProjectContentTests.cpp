#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "app/GameplayContentLoader.h"
#include "apps/content/ProjectContent.h"
#include "manifest/ContentJson.h"
#include "manifest/NpcContent.h"
#include "apps/content/animation/AnimationPresentationCatalog.h"
#include "assets/Assets.h"
#include "game/GameWorld.h"
#include "world/region/RegionLoader.h"
#include "../support/NativeFixtures.h"
#include "../support/TemporaryDirectory.h"

#include <algorithm>
#include <fstream>

namespace {
using namespace eld;
using namespace eld::app::content;

world::World loadRequiredRegions(const ProjectContent& project, asset::Assets& assets) {
    const world::RegionLoader loader(assets.regions, assets.locations);
    world::World world;
    for (auto id : project.regions) world.insertRegion(loader.load(*assets.regions.read(id)));
    return world;
}
}

TEST_CASE("Shared NPC and inventory rules agree with gameplay", "[unit]") {
    using namespace eld;
    const auto npc = manifest::readNpcRule(manifest::Json::parse(
        R"({"id":2,"health":150,"max_hit":8,"attack_ticks":4,"wander_radius":4,"wander_ticks":2,"leash":8,"loot":{"item":6,"quantity":1}})"));
    REQUIRE(game::validNpcRule(npc));
    REQUIRE(npc.loot.has_value());
    CHECK(npc.loot->item == game::ItemId{6});
    CHECK(npc.maxHealth == 150);
    CHECK(npc.respawnTicks == 35);
    auto invalid = npc;
    invalid.wanderRadius = 9;
    CHECK_FALSE(game::validNpcRule(invalid));

    const auto spawn = manifest::readNpcSpawn(manifest::Json::parse(R"({"npc":2,"tile":[2348,3302,0]})"));
    CHECK(spawn.definition == npc.id);
    CHECK(spawn.facing == world::FacingDirection::South);
    CHECK_THROWS_AS(manifest::readNpcSpawn(manifest::Json::parse(
        R"({"npc":2,"tile":[2348,3302,0],"facing":8})")), std::invalid_argument);

    const game::Inventory empty;
    for (auto limit : {0u, 1u, 10u, 100u}) {
        const game::ItemDefinition item{game::ItemId{6}, limit};
        for (auto count : {0u, 1u, 10u, 11u, 28u, 29u, 100u, 101u})
            CHECK(game::fitsEmptyInventory(item, count) == empty.canAdd(item, count));
    }
}

TEST_CASE("Project manifests reject bad schema, duplicate fields and out-of-range planes", "[unit]") {
    const eld::test::TemporaryDirectory dir;
    const auto root = dir.path();
    std::filesystem::create_directory(root / "worlds");
    const auto write = [&](std::string_view json) {
        std::ofstream file(root / "worlds/demo.json");
        file << json;
    };
    using Catch::Matchers::ContainsSubstring;
    write(R"({"version": 2})");
    CHECK_THROWS_WITH(load(root, "demo", "local"), ContainsSubstring("Unsupported content schema version"));
    write(R"({"version": 1, "version": 1})");
    CHECK_THROWS_WITH(load(root, "demo", "local"), ContainsSubstring("Duplicate field version"));
    write(R"({"version": 1, "profiles":{"local":{"compatibility_id":12,"start":[3200,3200,4]}}})");
    CHECK_THROWS_WITH(load(root, "demo", "local"), ContainsSubstring("plane are out of range"));
    write(R"({"version": 1, "profiles":{"a":{"compatibility_id":12},"b":{"compatibility_id":12}}})");
    CHECK_THROWS_WITH(load(root, "demo", "a"), ContainsSubstring("duplicate compatibility ID"));
    CHECK_THROWS_WITH(load(root, "../demo", "a"), ContainsSubstring("Invalid world name"));
    const auto csv = root / "bad.csv";
    std::ofstream(csv) << "item,1351,use,70000,,,,,Woodcut\n";
    CHECK_THROWS_WITH(eld::animation::presentation::AnimationPresentationCatalog(csv),
                      ContainsSubstring("invalid animation binding"));
}

TEST_CASE("Compatibility content retains native bindings, authoritative values and running tick rules",
          "[integration][native-cache]") {
    const auto cache = eld::test::nativeFixturePath("ELDORIA_ASSET_TEST_CACHE");
    if (!cache) SKIP("Set ELDORIA_ASSET_TEST_CACHE for compatibility profile verification");
    asset::Assets assets(*cache);
    const std::array names{"oakwatch", "melee", "skilling-draft", "combined-review"};
    const std::array<std::uint32_t, 4> ids{0x4f414b01, 0x4f414b02, 0x534b4c01, 0x52455601};
    for (std::size_t i = 0; i < names.size(); ++i) {
        CAPTURE(names[i]);
        const auto project = load(defaultDirectory(), "eldoria", names[i]);
        CHECK(project.compatibilityId == ids[i]);
        CHECK_NOTHROW(project.validateAssets(assets));
        const auto spatial = loadRequiredRegions(project, assets);
        const auto rules = elserver::loadGameplayContent(project, spatial);
        if (i != 2) {
            REQUIRE(rules.treeSpawns.size() == 1);
            CHECK(rules.treeSpawns[0].placementKey == "oakwatch.east-road.tree");
            CHECK(rules.treeSpawns[0].anchor == world::TilePosition{3235,3230,0});
            CHECK(rules.trees[0].experience == 250);
            CHECK(rules.trees[0].attemptTicks == 4);
            CHECK(rules.trees[0].minimumRespawnTicks == 16);
            CHECK(rules.trees[0].product.item == game::ItemId{i == 3 ? 1511u : 4u});
            CHECK(project.item(1)->nativeItem == 1351);
        }
        if (i >= 2) {
            CHECK(rules.rockSpawns.size() == 9);
            REQUIRE(rules.pickaxe);
            CHECK(rules.pickaxe->attemptTicks == 16);
            REQUIRE(rules.firemaking);
            CHECK(rules.firemaking->experience == 400);
            CHECK(rules.firemaking->ignitionTicks == 8);
            CHECK(rules.firemaking->lifetimeTicks == 200);
        }
        if (i == 1 || i == 3) {
            REQUIRE(rules.npcSpawns.size() == 1);
            CHECK(rules.npcSpawns[0].home == world::TilePosition{3228,3234,0});
            CHECK(rules.npcDefinitions[0].respawnTicks == 70);
            CHECK(project.npc(1)->nativeNpc == 100);
        }
    }
}

TEST_CASE("Authored project selects a spawn, native appearance and an authoritative harvest without C++ rules",
          "[integration][native-cache]") {
    const auto cache = eld::test::nativeFixturePath("ELDORIA_ASSET_TEST_CACHE");
    if (!cache) SKIP("Set ELDORIA_ASSET_TEST_CACHE for authored world verification");
    asset::Assets assets(*cache);
    auto project = load(defaultDirectory(), "eldoria", "orchard");
    REQUIRE_NOTHROW(project.validateAssets(assets));
    auto region = loadRequiredRegions(project, assets);
    auto rules = elserver::loadGameplayContent(project, region);
    {
        const eld::test::TemporaryDirectory dir;
        auto invalid = project;
        invalid.gameplay = dir.path() / "rules.json";
        auto data = eld::manifest::readJson(project.gameplay);
        auto bad = data;
        bad["npc_spawns"][0]["npc"] = 200;
        std::ofstream(invalid.gameplay) << bad;
        CHECK_THROWS_WITH(elserver::loadGameplayContent(invalid, region),
                          Catch::Matchers::ContainsSubstring("Invalid NPC spawn definition"));
        bad = data;
        bad["trees"][0]["product"]["item"] = 200;
        std::ofstream(invalid.gameplay) << bad;
        CHECK_THROWS_WITH(elserver::loadGameplayContent(invalid, region),
                          Catch::Matchers::ContainsSubstring("Invalid woodcutting tree definition"));
        bad = data;
        bad["trees"][0]["attempt_ticks"] = UINT32_MAX;
        std::ofstream(invalid.gameplay) << bad;
        CHECK_THROWS_WITH(elserver::loadGameplayContent(invalid, region),
                          Catch::Matchers::ContainsSubstring("Gameplay duration exceeds"));
    }

    REQUIRE(project.item(41));
    CHECK(project.item(41)->nativeItem == 1351);
    CHECK(project.npc(47)->nativeNpc == 100);
    game::GameWorld session(std::move(region), project.playerSpawns, project.playerLimit,
                            std::move(rules), [](std::uint32_t) { return 0; });
    const auto player = session.join();
    REQUIRE(player);
    CHECK(session.players().at(*player).position == project.initialTile);
    REQUIRE(session.npcs().size() == 1);
    CHECK(session.npcs().begin()->second.definition == game::NpcDefinitionId{47});
    REQUIRE(session.objects().size() == 1);
    const auto target = session.objects().begin()->second.ref;
    session.advanceTick({{*player, game::ChopCommand{1, target}}});
    for (int tick = 0; tick < 24 && session.objects().begin()->second.ready(); ++tick) session.advanceTick();
    CHECK_FALSE(session.objects().begin()->second.ready());
    const auto& state = session.players().at(*player);
    CHECK(state.skills.woodcuttingExperience() == 280);
    CHECK(std::ranges::any_of(state.inventory.slots(), [](const auto& entry) {
       return entry && entry->item == game::ItemId{44} && entry->quantity == 1;
    }));

    project.items.front().nativeItem = 65535;
    CHECK_THROWS_WITH(project.validateAssets(assets), Catch::Matchers::ContainsSubstring("missing native item 65535"));
}
