#include <catch2/catch_test_macros.hpp>

#include "CombatFixture.h"

namespace
{
    using namespace eld::game;
    using namespace eld::game::test;
}

TEST_CASE("A full inventory can exchange its sword with an equipped weapon")
{
    auto content = meleeContent();
    content.startingItems = {{Sword, 1}, {FixtureBlade, 1}, {Bones, 26}};
    content.groundItems.privateTicks = 0;
    auto spatial = spatialWorld(content);
    GameWorld world(std::move(spatial), {{5, 5, 0}, {6, 5, 0}}, 2, std::move(content));
    const auto player = world.join().value();
    const auto donor = world.join().value();
    const auto& state = world.players().at(player);
    const auto initial = state.inventory.revision();
    CHECK(reported(world.advanceTick({{player, EquipCommand{1, 0, initial, 0}}}),
        player, 1, OutcomePhase::Receipt, OutcomeCode::Completed));
    CHECK(state.equipment.weapon() == ItemStack{Sword, 1});
    CHECK(quantity(state.inventory, Sword) == 0);
    CHECK_FALSE(state.inventory.slots()[0]);

    world.advanceTick({{donor, DropCommand{1, 2, world.players().at(donor).inventory.revision(), 1}}});
    const auto visible = world.visibleGroundItems(player);
    REQUIRE(visible.size() == 1);
    world.advanceTick({{player, TakeCommand{2, visible[0].id}}});
    REQUIRE(quantity(state.inventory, Bones) == 27);
    CHECK(reported(world.advanceTick({{player, EquipCommand{3, 1, state.inventory.revision(), 1}}}),
        player, 3, OutcomePhase::Receipt, OutcomeCode::Completed));
    CHECK(state.equipment.weapon() == ItemStack{FixtureBlade, 1});
    CHECK(quantity(state.inventory, Sword) == 1);
    CHECK(quantity(state.inventory, Bones) == 27);
    CHECK(state.equipment.revision() == 2);

    world.advanceTick({{player, DropCommand{4, 2, state.inventory.revision(), 1}}});
    CHECK(reported(world.advanceTick({{player, UnequipCommand{5, EquipmentSlot::Weapon,
        state.inventory.revision(), 2}}}), player, 5, OutcomePhase::Receipt, OutcomeCode::Completed));
    CHECK_FALSE(state.equipment.weapon());
    CHECK(quantity(state.inventory, FixtureBlade) == 1);
}

TEST_CASE("Equipment revisions and authored weapon requirements gate transfers")
{
    auto content = meleeContent();
    content.equipment[1].requiredAttack = 5;
    content.startingItems = {{Sword, 1}, {FixtureBlade, 1}, {Bones, 1}};
    auto spatial = spatialWorld(content);
    GameWorld world(std::move(spatial), {{5, 5, 0}}, 1, std::move(content));
    const auto player = world.join().value();
    const auto& state = world.players().at(player);
    const auto initial = state.inventory.revision();
    const auto results = world.advanceTick({
        {player, EquipCommand{1, 1, initial, 0}},
        {player, EquipCommand{2, 2, initial, 0}},
        {player, EquipCommand{3, 0, initial, 1}},
        {player, EquipCommand{4, 0, initial - 1, 0}},
    });
    CHECK(reported(results, player, 1, OutcomePhase::Receipt, OutcomeCode::EquipmentLevelRequired));
    CHECK(reported(results, player, 2, OutcomePhase::Receipt, OutcomeCode::NotEquippable));
    CHECK(reported(results, player, 3, OutcomePhase::Receipt, OutcomeCode::StaleEquipment));
    CHECK(reported(results, player, 4, OutcomePhase::Receipt, OutcomeCode::StaleInventory));
    CHECK(state.inventory.revision() == initial);
    CHECK(state.equipment.revision() == 0);
    CHECK_FALSE(state.equipment.weapon());
    CHECK(state.skills.level(Skill::Attack) == 1);
    CHECK(state.skills.level(Skill::Hitpoints) == 10);
}

TEST_CASE("Unequipping into a full inventory keeps both containers intact")
{
    auto content = meleeContent();
    content.startingItems.push_back({Bones, 27});
    content.groundItems.privateTicks = 0;
    auto spatial = spatialWorld(content);
    GameWorld world(std::move(spatial), {{5, 5, 0}, {6, 5, 0}}, 2, std::move(content));
    const auto player = world.join().value();
    const auto donor = world.join().value();
    const auto& state = world.players().at(player);
    world.advanceTick({
        {player, EquipCommand{1, 0, state.inventory.revision(), 0}},
        {donor, DropCommand{1, 1, world.players().at(donor).inventory.revision(), 1}},
    });
    const auto visible = world.visibleGroundItems(player);
    REQUIRE(visible.size() == 1);
    CHECK(reported(world.advanceTick({{player, TakeCommand{2, visible[0].id}}}),
        player, 2, OutcomePhase::Terminal, OutcomeCode::Completed));
    const auto revision = state.inventory.revision();
    CHECK(reported(world.advanceTick({{player, UnequipCommand{3, EquipmentSlot::Weapon,
        revision, 1}}}), player, 3, OutcomePhase::Receipt, OutcomeCode::InventoryFull));
    CHECK(quantity(state.inventory, Bones) == 28);
    CHECK(state.inventory.revision() == revision);
    CHECK(state.equipment.revision() == 1);
    CHECK(state.equipment.weapon() == ItemStack{Sword, 1});
}
