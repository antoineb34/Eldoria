#include <cstdint>
#include <utility>

#include <catch2/catch_test_macros.hpp>

#include "GameplayFixture.h"

namespace
{
    using namespace eld::game;
    using namespace eld::game::test;
    using eld::world::TilePosition;
}

TEST_CASE("Drops guard the inventory revision and use the authoritative command-time tile")
{
    auto content = basicContent();
    content.startingItems.push_back({Coins, 100});
    auto spatial = spatialWorld(content);
    GameWorld world(std::move(spatial), {{6, 8, 0}}, 1, std::move(content));
    const auto player = world.join().value();
    const auto& inventory = world.players().at(player).inventory;
    const auto initialRevision = inventory.revision();
    const auto drops = world.advanceTick({
        {player, DropCommand{1, 1, initialRevision, 40}},
        {player, DropCommand{2, 1, initialRevision, 10}},
        {player, DropCommand{3, 28, initialRevision + 1, 1}},
        {player, DropCommand{4, 1, initialRevision + 1, 61}},
    });

    CHECK(reported(drops, player, 1, OutcomePhase::Receipt, OutcomeCode::Completed));
    CHECK(reported(drops, player, 2, OutcomePhase::Receipt, OutcomeCode::StaleInventory));
    CHECK(reported(drops, player, 3, OutcomePhase::Receipt, OutcomeCode::InvalidSlot));
    CHECK(reported(drops, player, 4, OutcomePhase::Receipt, OutcomeCode::InvalidQuantity));
    CHECK(quantity(inventory, Coins) == 60);
    CHECK(inventory.revision() == initialRevision + 1);
    const auto first = world.visibleGroundItems(player);
    REQUIRE(first.size() == 1);
    CHECK(first.front().stack == ItemStack{Coins, 40});
    CHECK(first.front().tile == TilePosition{6, 8, 0});

    world.advanceTick({
        {player, WalkCommand{5, {6, 8, 0}, {{7, 8, 0}}}},
        {player, DropCommand{6, 1, inventory.revision(), 10}},
    });
    const auto both = world.visibleGroundItems(player);
    REQUIRE(both.size() == 2);
    CHECK(both[0].id != both[1].id);
    CHECK(both[1].tile == TilePosition{6, 8, 0});
    CHECK(world.players().at(player).position == TilePosition{7, 8, 0});

    const auto take = world.advanceTick({{player, TakeCommand{7, first.front().id}}});
    CHECK(reported(take, player, 7, OutcomePhase::Terminal, OutcomeCode::Completed));
    CHECK(world.players().at(player).position == TilePosition{6, 8, 0});
    CHECK(quantity(inventory, Coins) == 90);
    const auto remaining = world.visibleGroundItems(player);
    REQUIRE(remaining.size() == 1);
    CHECK(remaining.front().id == both[1].id);
    CHECK(remaining.front().stack == ItemStack{Coins, 10});
}

TEST_CASE("Ground piles stay private through owner disconnect and expire before commands")
{
    auto content = basicContent();
    content.startingItems.push_back({Coins, 100});
    content.groundItems = {.privateTicks = 2, .lifetimeTicks = 4, .maxPiles = 8};
    auto spatial = spatialWorld(content);
    GameWorld world(std::move(spatial), {{5, 8, 0}, {4, 8, 0}}, 2, std::move(content));
    const auto owner = world.join().value();
    const auto other = world.join().value();
    const auto revision = world.players().at(owner).inventory.revision();
    world.advanceTick({{owner, DropCommand{1, 1, revision, 25}}});
    const auto privateView = world.visibleGroundItems(owner);
    REQUIRE(privateView.size() == 1);
    const auto id = privateView.front().id;
    CHECK(world.visibleGroundItems(other).empty());

    world.leave(owner);
    const auto replacement = world.join().value();
    CHECK(replacement != owner);
    const auto denied = world.advanceTick({{other, TakeCommand{1, id}}, {replacement, TakeCommand{1, id}}});
    CHECK(reported(denied, other, 1, OutcomePhase::Receipt, OutcomeCode::TargetUnavailable));
    CHECK(reported(denied, replacement, 1, OutcomePhase::Receipt, OutcomeCode::TargetUnavailable));
    CHECK(world.visibleGroundItems(other).empty());

    world.advanceTick();
    CHECK(world.tick() == 3);
    REQUIRE(world.visibleGroundItems(other).size() == 1);
    CHECK(world.visibleGroundItems(other).front().id == id);
    world.advanceTick();
    const auto expired = world.advanceTick({{other, TakeCommand{2, id}}});
    CHECK(world.tick() == 5);
    CHECK(reported(expired, other, 2, OutcomePhase::Receipt, OutcomeCode::TargetUnavailable));
    CHECK(world.visibleGroundItems(other).empty());
    CHECK(quantity(world.players().at(other).inventory, Coins) == 100);
}

TEST_CASE("Simultaneous pickup transfers one entire pile in interaction order")
{
    auto content = basicContent();
    content.startingItems.push_back({Coins, 100});
    content.groundItems.privateTicks = 0;
    auto spatial = spatialWorld(content);
    GameWorld world(std::move(spatial), {{6, 8, 0}, {7, 8, 0}}, 2, std::move(content));
    const auto owner = world.join().value();
    const auto other = world.join().value();
    const auto& ownerInventory = world.players().at(owner).inventory;
    world.advanceTick({{owner, DropCommand{1, 1, ownerInventory.revision(), 50}}});
    const auto visible = world.visibleGroundItems(other);
    REQUIRE(visible.size() == 1);
    const auto pile = visible.front().id;
    const auto outcomes = world.advanceTick({{other, TakeCommand{1, pile}}, {owner, TakeCommand{2, pile}}});
    CHECK(reported(outcomes, other, 1, OutcomePhase::Terminal, OutcomeCode::Completed));
    CHECK(reported(outcomes, owner, 2, OutcomePhase::Terminal, OutcomeCode::TargetUnavailable));
    CHECK(world.players().at(other).position == TilePosition{6, 8, 0});
    CHECK(quantity(ownerInventory, Coins) == 50);
    CHECK(quantity(world.players().at(other).inventory, Coins) == 150);
    CHECK(world.visibleGroundItems(other).empty());
    const auto retry = world.advanceTick({{other, TakeCommand{1, pile}}, {other, TakeCommand{2, pile}}});
    CHECK(reported(retry, other, 1, OutcomePhase::Receipt, OutcomeCode::Duplicate));
    CHECK(reported(retry, other, 2, OutcomePhase::Receipt, OutcomeCode::TargetUnavailable));
    CHECK(quantity(world.players().at(other).inventory, Coins) == 150);
}

TEST_CASE("Failed ground transfers preserve the inventory quantity and pile")
{
    auto content = basicContent();
    content.startingItems.push_back({Logs, 27});
    content.groundItems.privateTicks = 0;
    content.groundItems.maxPiles = 1;
    auto spatial = spatialWorld(content);
    GameWorld world(std::move(spatial), {{5, 8, 0}, {4, 8, 0}}, 2, std::move(content));
    const auto owner = world.join().value();
    const auto other = world.join().value();
    const auto& ownerInventory = world.players().at(owner).inventory;
    const auto& otherInventory = world.players().at(other).inventory;
    world.advanceTick({{owner, DropCommand{1, 1, ownerInventory.revision(), 1}}});
    const auto visible = world.visibleGroundItems(other);
    REQUIRE(visible.size() == 1);
    const auto pile = visible.front().id;
    const auto ownerRevision = ownerInventory.revision();

    const auto outcomes = world.advanceTick({
        {owner, DropCommand{2, 2, ownerRevision, 1}},
        {other, TakeCommand{1, pile}},
    });
    CHECK(reported(outcomes, owner, 2, OutcomePhase::Receipt, OutcomeCode::GroundCapacity));
    CHECK(reported(outcomes, other, 1, OutcomePhase::Receipt, OutcomeCode::InventoryFull));
    CHECK(ownerInventory.revision() == ownerRevision);
    CHECK(quantity(ownerInventory, Logs) == 26);
    CHECK(quantity(otherInventory, Logs) == 27);
    REQUIRE(world.visibleGroundItems(other).size() == 1);
    CHECK(world.visibleGroundItems(other).front().id == pile);

    CHECK(reported(world.advanceTick({{owner, TakeCommand{3, pile}}}),
        owner, 3, OutcomePhase::Terminal, OutcomeCode::Completed));
    CHECK(quantity(ownerInventory, Logs) == 27);
    world.advanceTick({{owner, DropCommand{4, 1, ownerInventory.revision(), 1}}});
    REQUIRE(world.visibleGroundItems(other).size() == 1);
    CHECK(world.visibleGroundItems(other).front().id != pile);
}

TEST_CASE("Pile expiry cancels an approach before its next movement step")
{
    auto content = basicContent();
    content.startingItems.push_back({Coins, 100});
    content.groundItems = {.privateTicks = 0, .lifetimeTicks = 2, .maxPiles = 8};
    auto spatial = spatialWorld(content);
    GameWorld world(std::move(spatial), {{5, 8, 0}, {2, 8, 0}}, 2, std::move(content));
    const auto owner = world.join().value();
    const auto other = world.join().value();
    const auto revision = world.players().at(owner).inventory.revision();
    world.advanceTick({{owner, DropCommand{1, 1, revision, 10}}});
    const auto visible = world.visibleGroundItems(other);
    REQUIRE(visible.size() == 1);
    world.advanceTick({{other, TakeCommand{1, visible.front().id}}});
    CHECK(world.players().at(other).position == TilePosition{3, 8, 0});
    CHECK(reported(world.advanceTick(), other, 1, OutcomePhase::Terminal, OutcomeCode::TargetUnavailable));
    CHECK_FALSE(world.players().at(other).interaction);
    CHECK(world.players().at(other).position == TilePosition{3, 8, 0});
}

TEST_CASE("Dropping a carried axe rechecks the action before a due harvest")
{
    auto content = basicContent();
    bool spareAxe = false;
    SECTION("losing the only axe cancels the attempt") {}
    SECTION("a fallback axe keeps the deadline") {
        spareAxe = true;
        content.startingItems.push_back({Iron, 1});
    }
    auto spatial = spatialWorld(content);
    int rolls = 0;
    GameWorld world(std::move(spatial), {{7, 8, 0}}, 1, std::move(content),
        [&](auto) { ++rolls; return 0; });
    const auto player = world.join().value();
    const auto ref = world.objects().begin()->second.ref;
    const auto& state = world.players().at(player);
    world.advanceTick({{player, ChopCommand{1, ref}}});
    if (spareAxe) {
        const auto dropped = world.advanceTick({
            {player, DropCommand{2, 1, state.inventory.revision(), 1}},
        });
        CHECK(reported(dropped, player, 2, OutcomePhase::Receipt, OutcomeCode::Completed));
        REQUIRE(state.interaction);
        const auto& pose = std::get<WoodcuttingAction>(state.interaction->action);
        CHECK(pose.axe == Bronze);
        CHECK(pose.poseStartTick == 2);
        CHECK(pose.nextAttemptTick == 3);
        CHECK(rolls == 0);
    } else {
        world.advanceTick();
    }
    const auto result = spareAxe ? world.advanceTick() : world.advanceTick({
        {player, DropCommand{2, 0, state.inventory.revision(), 1}},
    });
    CHECK_FALSE(state.interaction);
    REQUIRE(world.visibleGroundItems(player).size() == 1);
    if (spareAxe) {
        CHECK(reported(result, player, 1, OutcomePhase::Terminal, OutcomeCode::Completed));
        CHECK(quantity(state.inventory, Logs) == 1);
        CHECK(state.skills.woodcuttingExperience() == 250);
        CHECK_FALSE(world.objects().at(ref.id).ready());
        CHECK(rolls == 1);
    } else {
        CHECK(reported(result, player, 2, OutcomePhase::Receipt, OutcomeCode::Completed));
        CHECK(reported(result, player, 1, OutcomePhase::Terminal, OutcomeCode::AxeRequired));
        CHECK(quantity(state.inventory, Logs) == 0);
        CHECK(state.skills.woodcuttingExperience() == 0);
        CHECK(world.objects().at(ref.id).ready());
        CHECK(rolls == 0);
    }
}

TEST_CASE("Two same-definition trees can each yield once on the same tick")
{
    auto content = basicContent();
    content.treeSpawns.push_back({"west-of-player", RegularTree, {10, 8, 0}, 1, 2});
    content.groundItems.privateTicks = 1;
    auto spatial = spatialWorld(content);
    int rolls = 0;
    GameWorld world(std::move(spatial), {{7, 8, 0}, {8, 7, 0}, {11, 8, 0}}, 3, std::move(content),
        [&](auto) { ++rolls; return 0; });
    const auto first = world.join().value();
    const auto second = world.join().value();
    const auto third = world.join().value();
    const auto one = world.objects().begin()->second.ref;
    const auto two = world.objects().rbegin()->second.ref;
    REQUIRE(one.id != two.id);
    world.advanceTick({{second, ChopCommand{1, one}}, {first, ChopCommand{1, one}}, {third, ChopCommand{1, two}}});
    world.advanceTick();
    const auto outcomes = world.advanceTick();
    CHECK(reported(outcomes, first, 1, OutcomePhase::Terminal, OutcomeCode::TargetUnavailable));
    CHECK(reported(outcomes, second, 1, OutcomePhase::Terminal, OutcomeCode::Completed));
    CHECK(reported(outcomes, third, 1, OutcomePhase::Terminal, OutcomeCode::Completed));

    for (const auto id : {first, second, third}) {
        const auto& state = world.players().at(id);
        CHECK_FALSE(state.interaction);
        CHECK(quantity(state.inventory, Logs) == (id == first ? 0 : 1));
        CHECK(state.skills.woodcuttingExperience() == (id == first ? 0 : 250));
    }
    CHECK(rolls == 2);
    CHECK_FALSE(world.objects().at(one.id).ready());
    CHECK_FALSE(world.objects().at(two.id).ready());

    const auto& winner = world.players().at(second);
    CHECK(reported(world.advanceTick({{second, DropCommand{2, 1, winner.inventory.revision(), 1}}}),
        second, 2, OutcomePhase::Receipt, OutcomeCode::Completed));
    CHECK(quantity(winner.inventory, Logs) == 0);
    CHECK(world.visibleGroundItems(first).empty());
    const auto dropped = world.visibleGroundItems(second);
    REQUIRE(dropped.size() == 1);
    const auto pile = dropped.front().id;
    CHECK(reported(world.advanceTick({{first, TakeCommand{2, pile}}}),
        first, 2, OutcomePhase::Receipt, OutcomeCode::Accepted));
    CHECK(reported(world.advanceTick(), first, 2, OutcomePhase::Terminal, OutcomeCode::Completed));
    CHECK(quantity(world.players().at(first).inventory, Logs) == 1);
    CHECK(world.players().at(first).skills.woodcuttingExperience() == 0);
    CHECK(winner.skills.woodcuttingExperience() == 250);
    CHECK(world.visibleGroundItems(first).empty());
}
