#include <catch2/catch_test_macros.hpp>

#include "CombatFixture.h"

namespace
{
    using namespace eld::game;
    using namespace eld::game::test;
    using eld::world::TilePosition;

    const MeleeSwing& swingAt(const GameWorld& world, std::size_t index = 0)
    {
        const auto events = world.combatEvents();
        REQUIRE(index < events.size());
        return std::get<MeleeSwing>(events[index]);
    }

    std::vector<CommandOutcome> equipAndAttack(GameWorld& world, PlayerId player, NpcRef npc)
    {
        const auto& state = world.players().at(player);
        return world.advanceTick({
            {player, EquipCommand{1, 0, state.inventory.revision(), state.equipment.revision()}},
            {player, AttackNpcCommand{2, npc}},
        });
    }
}

TEST_CASE("Melee keeps accuracy ties, accurate zeroes, and damage as distinct outcomes")
{
    auto content = goblinContent();
    content.npcDefinitions.front().retaliationDelayTicks = 20;
    auto spatial = spatialWorld(content);
    const std::vector<std::uint32_t> rolls{0, 0, 1, 0, 0, 1, 0, 1};
    std::size_t next = 0;
    GameWorld world(std::move(spatial), {{9, 10, 0}}, 1, std::move(content),
        [&](auto) { return rolls.at(next++); });
    const auto player = world.join().value();
    const auto& state = world.players().at(player);
    const auto npc = world.npcs().begin()->second.ref;
    CHECK(reported(equipAndAttack(world, player, npc), player, 2, OutcomePhase::Receipt, OutcomeCode::Accepted));
    CHECK_FALSE(swingAt(world).accurate);
    CHECK(swingAt(world).damage == 0);
    REQUIRE(next == 2);

    for (int tick = 2; tick <= 5; ++tick) {
        world.advanceTick();
    }
    CHECK(swingAt(world).accurate);
    CHECK(swingAt(world).damage == 0);
    CHECK(swingAt(world).serial == 2);
    CHECK(state.skills.experience(Skill::Attack) == 0);
    CHECK(state.skills.experience(Skill::Hitpoints) == 11'540);

    for (int tick = 6; tick <= 9; ++tick) {
        world.advanceTick();
    }
    CHECK(swingAt(world).damage == 1);
    CHECK(swingAt(world).targetHpAfter == 4);
    CHECK(swingAt(world).target == ActorRef{npc});
    CHECK(state.skills.experience(Skill::Attack) == 40);
    CHECK(state.skills.experience(Skill::Hitpoints) == 11'553);
    CHECK(next == rolls.size());
}

TEST_CASE("Cancellation, switching weapons and switching NPCs preserve the actor cooldown")
{
    auto content = goblinContent();
    content.startingItems.push_back({FixtureBlade, 1});
    content.npcDefinitions.front().retaliationDelayTicks = 20;
    content.npcSpawns.push_back({Goblin, {9, 11, 0}});
    auto spatial = spatialWorld(content);
    GameWorld world(std::move(spatial), {{9, 10, 0}}, 1, std::move(content), [](auto) { return 0; });
    const auto player = world.join().value();
    const auto& state = world.players().at(player);
    const auto first = world.npcs().begin()->second.ref;
    const auto second = world.npcs().rbegin()->second.ref;
    equipAndAttack(world, player, first);
    CHECK(swingAt(world).weapon == Sword);
    CHECK(state.nextAttackTick == 5);

    world.advanceTick({
        {player, CancelCommand{3, 2}},
        {player, EquipCommand{4, 1, state.inventory.revision(), state.equipment.revision()}},
        {player, AttackNpcCommand{5, second}},
    });
    CHECK(world.combatEvents().empty());
    CHECK(state.nextAttackTick == 5);
    const auto repeat = world.advanceTick({{player, AttackNpcCommand{6, second}}});
    REQUIRE(repeat.size() == 1);
    CHECK(repeat.front().code == OutcomeCode::AlreadyActive);
    CHECK(repeat.front().relatedActionSequence == 5);
    CHECK(world.combatEvents().empty());

    world.advanceTick({{player, CancelCommand{7, 5}}, {player, AttackNpcCommand{8, first}}});
    CHECK(world.combatEvents().empty());
    world.advanceTick();
    CHECK(swingAt(world).tick == 5);
    CHECK(swingAt(world).target == ActorRef{first});
    CHECK(swingAt(world).weapon == FixtureBlade);
    CHECK(state.nextAttackTick == 7);
}

TEST_CASE("An attack approach routes around a blocked edge to a cardinal opening")
{
    auto content = goblinContent();
    content.npcDefinitions.front().leashRadius = 5;
    auto spatial = spatialWorld(content);
    auto& collision = spatial.regionAt({10, 10, 0})->collision;
    collision.blockEdge({10, 10, 0}, -1, 0);
    collision.blockEdge({10, 10, 0}, 0, 1);
    collision.blockEdge({10, 10, 0}, 0, -1);
    GameWorld world(std::move(spatial), {{8, 10, 0}}, 1, std::move(content), [](auto) { return 0; });
    const auto player = world.join().value();
    const auto ref = world.npcs().begin()->second.ref;
    const auto& state = world.players().at(player);
    CHECK(reported(equipAndAttack(world, player, ref),
        player, 2, OutcomePhase::Receipt, OutcomeCode::Accepted));
    CHECK(world.combatEvents().empty());
    for (int step = 0; step < 15 && world.combatEvents().empty(); ++step) {
        world.advanceTick();
    }
    CHECK(swingAt(world).attacker == ActorRef{PlayerRef{player, 1}});
    CHECK(state.position == TilePosition{11, 10, 0});
    CHECK(state.facing == eld::world::FacingDirection::West);
}

TEST_CASE("A Goblin retaliates inside its leash and returns home when the target leaves it")
{
    auto content = goblinContent();
    content.npcDefinitions.front().leashRadius = 2;
    auto spatial = spatialWorld(content);
    const std::vector<std::uint32_t> rolls{1, 0, 1, 1, 0, 1};
    std::size_t next = 0;
    GameWorld world(std::move(spatial), {{9, 10, 0}}, 1, std::move(content),
        [&](auto) { return rolls.at(next++); });
    const auto player = world.join().value();
    const auto& state = world.players().at(player);
    const auto& npc = world.npcs().begin()->second;
    equipAndAttack(world, player, npc.ref);
    CHECK(npc.health.current == 4);
    world.advanceTick({{player, WalkCommand{3, {9, 10, 0}, {{8, 10, 0}, {7, 10, 0}, {6, 10, 0}}}}});
    CHECK(npc.position == TilePosition{9, 10, 0});
    CHECK(swingAt(world).attacker == ActorRef{npc.ref});
    CHECK(state.health.current == 9);

    world.advanceTick();
    CHECK(npc.position == npc.home);
    CHECK(npc.health.current == npc.health.maximum);
    CHECK_FALSE(npc.retaliatingTo);
    CHECK(world.combatEvents().empty());
    CHECK(state.skills.experience(Skill::Attack) == 40);
}

TEST_CASE("Overkill credits only applied damage and immediately ends the NPC life")
{
    auto content = goblinContent();
    content.equipment.front().meleeStrength = 600;
    content.npcDefinitions.front().maxHealth = 2;
    auto spatial = spatialWorld(content);
    std::size_t draws = 0;
    GameWorld world(std::move(spatial), {{9, 10, 0}}, 1, std::move(content),
        [&](auto upper) { return ++draws == 2 ? 0 : upper - 1; });
    const auto player = world.join().value();
    const auto& npc = world.npcs().begin()->second;
    const auto ref = npc.ref;
    const auto receipts = equipAndAttack(world, player, ref);
    CHECK(reported(receipts, player, 2, OutcomePhase::Terminal, OutcomeCode::Completed));
    CHECK(swingAt(world).targetHpAfter == 0);
    CHECK(swingAt(world).damage == 2);
    CHECK(npc.phase == LifePhase::Dying);
    CHECK(world.players().at(player).skills.experience(Skill::Attack) == 80);
    CHECK(world.players().at(player).skills.experience(Skill::Hitpoints) == 11'566);
    CHECK(reported(world.advanceTick({{player, AttackNpcCommand{3, ref}}}),
        player, 3, OutcomePhase::Receipt, OutcomeCode::TargetUnavailable));
    CHECK(draws == 3);
}
