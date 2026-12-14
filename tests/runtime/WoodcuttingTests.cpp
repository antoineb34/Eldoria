#include <cstdint>
#include <stdexcept>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "GameplayFixture.h"

namespace
{
    using namespace eld::game;
    using namespace eld::game::test;
    using eld::world::FacingDirection;
    using eld::world::TilePosition;
}

TEST_CASE("Inventory uses 28 fixed slots and checks the capacity of each item")
{
    Inventory inventory;
    const ItemDefinition logs{Logs, 1};
    const ItemDefinition coins{Coins, 1000};
    REQUIRE(inventory.add(coins, 30));
    REQUIRE(inventory.add(logs, 27));
    CHECK(inventory.slots().front() == ItemStack{Coins, 30});
    CHECK(inventory.slots().back() == ItemStack{Logs, 1});
    CHECK_FALSE(inventory.add(logs, 1));
    CHECK_FALSE(inventory.add(coins, 0));
    CHECK_FALSE(inventory.add(coins, 971));
    CHECK(inventory.revision() == 2);
    REQUIRE(inventory.add(coins, 970));
    CHECK(inventory.slots().front() == ItemStack{Coins, 1000});
    CHECK(inventory.revision() == 3);
}

TEST_CASE("Woodcutting levels use fixed point XP and saturating progression")
{
    SkillBook skills;
    CHECK(skills.woodcuttingLevel() == 1);
    skills.addWoodcuttingExperience(829);
    CHECK(skills.woodcuttingLevel() == 1);
    skills.addWoodcuttingExperience(1);
    CHECK(skills.woodcuttingLevel() == 2);
    skills.addWoodcuttingExperience(4290);
    CHECK(skills.woodcuttingLevel() == 6);
    skills.addWoodcuttingExperience(130'344'310 - 5120);
    CHECK(skills.woodcuttingLevel() == 99);
    skills.addWoodcuttingExperience(UINT32_MAX);
    CHECK(skills.woodcuttingExperience() == SkillBook::MaximumExperience);
}

TEST_CASE("Approach, ticks, harvest and respawn use one authoritative tree instance")
{
    auto content = basicContent();
    auto spatial = spatialWorld(content);
    std::vector<std::uint32_t> bounds;
    GameWorld world(std::move(spatial), {{5, 8, 0}}, 1, std::move(content),
        [&](std::uint32_t bound) {
            bounds.push_back(bound);
            return bounds.size() == 1 ? 255u : 0u;
        });
    const auto player = world.join().value();
    const auto standing = world.objects().begin()->second.ref;
    CHECK(reported(world.advanceTick({{player, ChopCommand{1, standing}}}),
        player, 1, OutcomePhase::Receipt, OutcomeCode::Accepted));
    CHECK(world.players().at(player).position == TilePosition{6, 8, 0});
    CHECK(std::holds_alternative<Approach>(world.players().at(player).interaction->action));

    world.advanceTick();
    const auto& arrived = world.players().at(player);
    CHECK(arrived.position == TilePosition{7, 8, 0});
    CHECK(arrived.facing == FacingDirection::East);
    CHECK(std::get<WoodcuttingAction>(arrived.interaction->action).poseStartTick == 2);

    world.advanceTick();
    CHECK(bounds.empty());
    world.advanceTick();
    CHECK(bounds == std::vector<std::uint32_t>{256});
    CHECK(quantity(arrived.inventory, Logs) == 0);
    CHECK(arrived.skills.woodcuttingExperience() == 0);

    world.advanceTick();
    REQUIRE(reported(world.advanceTick(), player, 1, OutcomePhase::Terminal, OutcomeCode::Completed));
    CHECK(bounds == std::vector<std::uint32_t>{256, 256});
    CHECK(quantity(arrived.inventory, Logs) == 1);
    CHECK(arrived.skills.woodcuttingExperience() == 250);
    CHECK_FALSE(arrived.interaction);
    CHECK(world.objects().at(standing.id).ref.revision == standing.revision + 1);
    CHECK(world.objects().at(standing.id).respawnTick == 9);

    world.advanceTick();
    world.advanceTick();
    CHECK_FALSE(world.objects().at(standing.id).ready());
    CHECK(reported(world.advanceTick({{player, ChopCommand{2, standing}}}),
        player, 2, OutcomePhase::Receipt, OutcomeCode::StaleTarget));
    CHECK(world.objects().at(standing.id).ready());
    const auto restored = world.objects().at(standing.id).ref;
    CHECK(restored.revision == standing.revision + 2);
    CHECK(reported(world.advanceTick({{player, ChopCommand{3, restored}}}),
        player, 3, OutcomePhase::Receipt, OutcomeCode::Accepted));
}

TEST_CASE("Tree access uses effective planes and cardinal edges across a region seam")
{
    auto content = basicContent();
    content.treeSpawns.front().anchor = {64, 8, 0};
    auto spatial = spatialWorld(content);
    spatial.regionAt({64, 8, 0})->collision.blockEdge({64, 8, 0}, -1, 0);
    GameWorld world(std::move(spatial), {{61, 8, 1}, {62, 8, 0}}, 2, std::move(content),
        [](auto) { return 0; });
    const auto upper = world.join().value();
    const auto lower = world.join().value();
    const auto ref = world.objects().begin()->second.ref;
    auto outcomes = world.advanceTick({{upper, ChopCommand{1, ref}}, {lower, ChopCommand{1, ref}}});
    CHECK(reported(outcomes, upper, 1, OutcomePhase::Receipt, OutcomeCode::WrongPlane));
    CHECK(reported(outcomes, lower, 1, OutcomePhase::Receipt, OutcomeCode::Accepted));
    for (int tick = 0; tick < 8; ++tick) {
        const auto& interaction = world.players().at(lower).interaction;
        REQUIRE(interaction);
        if (!std::holds_alternative<Approach>(interaction->action)) {
            break;
        }
        world.advanceTick();
    }
    const auto& state = world.players().at(lower);
    REQUIRE(state.interaction);
    CHECK(std::holds_alternative<WoodcuttingAction>(state.interaction->action));
    CHECK(state.position == TilePosition{63, 9, 0});
    CHECK(state.facing == FacingDirection::East);
}

TEST_CASE("Woodcutting distinguishes tree level, tool access and product capacity")
{
    auto content = basicContent();
    auto expected = OutcomeCode::Accepted;
    SECTION("tree skill gate") {
        content.trees.front().requiredLevel = 15;
        expected = OutcomeCode::TreeLevelRequired;
    }
    SECTION("missing axe") {
        content.startingItems.clear();
        expected = OutcomeCode::AxeRequired;
    }
    SECTION("axe skill gate") {
        content.startingItems = {{Steel, 1}};
        expected = OutcomeCode::AxeLevelRequired;
    }
    SECTION("full inventory") {
        content.startingItems.push_back({Logs, 27});
        expected = OutcomeCode::InventoryFull;
    }
    SECTION("highest eligible tier") {
        content.startingItems = {{Bronze, 1}, {Iron, 1}, {Steel, 1}};
    }

    auto spatial = spatialWorld(content);
    GameWorld world(std::move(spatial), {{7, 8, 0}}, 1, std::move(content));
    const auto player = world.join().value();
    const auto ref = world.objects().begin()->second.ref;
    CHECK(reported(world.advanceTick({{player, ChopCommand{1, ref}}}),
        player, 1, OutcomePhase::Receipt, expected));
    const auto& state = world.players().at(player);
    if (expected == OutcomeCode::Accepted) {
        REQUIRE(state.interaction);
        CHECK(std::get<WoodcuttingAction>(state.interaction->action).axe == Iron);
    } else {
        CHECK_FALSE(state.interaction);
    }
}

TEST_CASE("Deduplication and cancellation keep a due chop from executing")
{
    auto content = basicContent();
    auto spatial = spatialWorld(content);
    int rolls = 0;
    GameWorld world(std::move(spatial), {{7, 8, 0}}, 1, std::move(content),
        [&](auto) { ++rolls; return 0; });
    const auto player = world.join().value();
    const auto ref = world.objects().begin()->second.ref;
    world.advanceTick({{player, ChopCommand{1, ref}}});
    const auto retry = world.advanceTick({{player, ChopCommand{1, ref}}, {player, ChopCommand{2, ref}}});
    CHECK(reported(retry, player, 1, OutcomePhase::Receipt, OutcomeCode::Duplicate));
    CHECK(std::ranges::find(retry, CommandOutcome{
        player, 2, OutcomePhase::Receipt, OutcomeCode::AlreadyActive, 1}) != retry.end());
    const auto& state = world.players().at(player);
    REQUIRE(state.interaction);
    CHECK(state.interaction->sequence == 1);
    CHECK(std::get<WoodcuttingAction>(state.interaction->action).nextAttemptTick == 3);
    const auto outcomes = world.advanceTick({
        {player, ChopCommand{3, ref}}, {player, CancelCommand{4, 2}}, {player, CancelCommand{5, 1}}});
    CHECK(std::ranges::find(outcomes, CommandOutcome{
        player, 3, OutcomePhase::Receipt, OutcomeCode::AlreadyActive, 1}) != outcomes.end());
    CHECK(reported(outcomes, player, 4, OutcomePhase::Receipt, OutcomeCode::TargetUnavailable));
    CHECK(reported(outcomes, player, 1, OutcomePhase::Terminal, OutcomeCode::Cancelled));
    CHECK_FALSE(state.interaction);
    CHECK(quantity(state.inventory, Logs) == 0);
    CHECK(state.skills.woodcuttingExperience() == 0);
    CHECK(world.objects().at(ref.id).ready());
    CHECK(rolls == 0);
}

TEST_CASE("A failed respawn draw leaves reward, skill and stage available for retry")
{
    auto content = basicContent();
    content.trees.front().maximumRespawnTicks = 4;
    auto spatial = spatialWorld(content);
    bool failRespawn = true;
    GameWorld world(std::move(spatial), {{7, 8, 0}}, 1, std::move(content),
        [&](auto bound) { return failRespawn && bound == 2 ? bound : 0; });
    const auto player = world.join().value();
    const auto ref = world.objects().begin()->second.ref;
    world.advanceTick({{player, ChopCommand{1, ref}}});
    world.advanceTick();
    CHECK_THROWS_AS(world.advanceTick(), std::logic_error);
    const auto& state = world.players().at(player);
    CHECK(quantity(state.inventory, Logs) == 0);
    CHECK(state.skills.woodcuttingExperience() == 0);
    CHECK(world.objects().at(ref.id).ref == ref);
    CHECK(world.objects().at(ref.id).ready());

    failRespawn = false;
    CHECK(reported(world.advanceTick(), player, 1, OutcomePhase::Terminal, OutcomeCode::Completed));
    CHECK(quantity(state.inventory, Logs) == 1);
    CHECK(state.skills.woodcuttingExperience() == 250);
    CHECK_FALSE(world.objects().at(ref.id).ready());
}

TEST_CASE("A tree outside the configured approach budget cannot be chopped")
{
    auto content = basicContent();
    content.maxApproachSteps = 2;
    auto spatial = spatialWorld(content);
    GameWorld world(std::move(spatial), {{2, 8, 0}}, 1, std::move(content));
    const auto player = world.join().value();
    const auto ref = world.objects().begin()->second.ref;
    CHECK(reported(world.advanceTick({{player, ChopCommand{1, ref}}}),
        player, 1, OutcomePhase::Receipt, OutcomeCode::NoRoute));
    CHECK_FALSE(world.players().at(player).interaction);
    CHECK(world.players().at(player).position == TilePosition{2, 8, 0});
}

TEST_CASE("A manual walk or departure on the due tick ends woodcutting")
{
    auto content = basicContent();
    auto spatial = spatialWorld(content);
    int rolls = 0;
    GameWorld world(std::move(spatial), {{7, 8, 0}}, 1, std::move(content),
        [&](auto) { ++rolls; return 0; });
    const auto player = world.join().value();
    const auto ref = world.objects().begin()->second.ref;
    world.advanceTick({{player, ChopCommand{1, ref}}});
    world.advanceTick();

    SECTION("a walk in the due tick replaces the chop") {
        const auto outcomes = world.advanceTick({{player, WalkCommand{2, {7, 8, 0}, {{6, 8, 0}}}}});
        CHECK(reported(outcomes, player, 1, OutcomePhase::Terminal, OutcomeCode::Replaced));
        CHECK(reported(outcomes, player, 2, OutcomePhase::Receipt, OutcomeCode::Accepted));
        const auto& state = world.players().at(player);
        CHECK_FALSE(state.interaction);
        CHECK(state.position == TilePosition{6, 8, 0});
        CHECK(state.skills.woodcuttingExperience() == 0);
    }
    SECTION("a new player starts without the departed player's action") {
        world.leave(player);
        const auto rejoined = world.join().value();
        CHECK(rejoined != player);
        world.advanceTick();
        const auto& state = world.players().at(rejoined);
        CHECK_FALSE(state.interaction);
        CHECK(state.skills.woodcuttingExperience() == 0);
    }
    CHECK(rolls == 0);
    CHECK(world.objects().at(ref.id).ready());
}
