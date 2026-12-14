#include <catch2/catch_test_macros.hpp>

#include "../../src/apps/elserver/app/OakwatchMeleeContent.h"
#include "CombatFixture.h"

namespace
{
    using namespace eld::game;
    using namespace eld::game::test;
    using eld::world::TilePosition;

    GameWorld::RandomRoll oneDamage()
    {
        return [draw = 0u](std::uint32_t) mutable { return draw++ % 3 == 1 ? 0 : 1; };
    }

    GameplayContent lootContent()
    {
        auto content = goblinContent();
        auto& goblin = content.npcDefinitions.front();
        goblin.loot = ItemStack{Bones, 1};
        goblin.retaliationDelayTicks = 40;
        return content;
    }

    PlayerCommand equipSword(GameWorld& world, PlayerId player)
    {
        const auto& state = world.players().at(player);
        return {player, EquipCommand{1, 0, state.inventory.revision(), state.equipment.revision()}};
    }
}

TEST_CASE("The highest damage contributor receives private loot despite another player landing the kill")
{
    auto content = lootContent();
    content.npcDefinitions.front().maxHealth = 3;
    auto spatial = spatialWorld(content);
    GameWorld world(std::move(spatial), {{9, 10, 0}, {10, 9, 0}}, 2, std::move(content), oneDamage());
    const auto winner = world.join().value();
    const auto killer = world.join().value();
    const auto ref = world.npcs().begin()->second.ref;
    world.advanceTick({equipSword(world, winner), equipSword(world, killer), {winner, AttackNpcCommand{2, ref}}});
    for (int tick = 2; tick <= 5; ++tick) {
        world.advanceTick();
    }
    const auto defeat = world.advanceTick({{killer, AttackNpcCommand{2, ref}}});
    CHECK(reported(defeat, killer, 2, OutcomePhase::Terminal, OutcomeCode::Completed));
    CHECK(world.players().at(winner).skills.experience(Skill::Attack) == 80);
    CHECK(world.players().at(killer).skills.experience(Skill::Attack) == 40);
    CHECK(world.visibleGroundItems(winner).empty());
    world.advanceTick();
    world.advanceTick();

    const auto piles = world.visibleGroundItems(winner);
    REQUIRE(piles.size() == 1);
    CHECK(piles[0].stack == ItemStack{Bones, 1});
    CHECK(world.visibleGroundItems(killer).empty());
    const auto take = world.advanceTick({
        {killer, TakeCommand{3, piles[0].id}}, {winner, TakeCommand{3, piles[0].id}},
    });
    CHECK(reported(take, killer, 3, OutcomePhase::Receipt, OutcomeCode::TargetUnavailable));
    CHECK(reported(take, winner, 3, OutcomePhase::Terminal, OutcomeCode::Completed));
    CHECK(quantity(world.players().at(winner).inventory, Bones) == 1);
    CHECK(world.visibleGroundItems(winner).empty());
    CHECK(world.players().at(winner).skills.experience(Skill::Attack) == 80);
}

TEST_CASE("Tied NPC damage gives the pile to the first damaging player")
{
    auto content = lootContent();
    content.npcDefinitions.front().maxHealth = 2;
    auto spatial = spatialWorld(content);
    GameWorld world(std::move(spatial), {{9, 10, 0}, {10, 9, 0}}, 2, std::move(content), oneDamage());
    const auto firstId = world.join().value();
    const auto firstHit = world.join().value();
    const auto ref = world.npcs().begin()->second.ref;
    world.advanceTick({
        equipSword(world, firstId), equipSword(world, firstHit),
        {firstHit, AttackNpcCommand{2, ref}}, {firstId, AttackNpcCommand{2, ref}},
    });
    CHECK(world.players().at(firstHit).skills.experience(Skill::Attack) == 40);
    CHECK(world.players().at(firstId).skills.experience(Skill::Attack) == 40);
    world.advanceTick();
    world.advanceTick();
    REQUIRE(world.visibleGroundItems(firstHit).size() == 1);
    CHECK(world.visibleGroundItems(firstId).empty());
}

TEST_CASE("A full ground store defers the saved loot without awarding a second kill")
{
    auto content = lootContent();
    auto& goblin = content.npcDefinitions.front();
    goblin.maxHealth = 1;
    goblin.deathTicks = 1;
    goblin.respawnTicks = 1;
    content.groundItems = {.privateTicks = 0, .lifetimeTicks = 3, .maxPiles = 1};
    content.startingItems.push_back({Bones, 1});
    auto spatial = spatialWorld(content);
    GameWorld world(std::move(spatial), {{9, 10, 0}}, 1, std::move(content), oneDamage());
    const auto player = world.join().value();
    const auto& state = world.players().at(player);
    const auto& npc = world.npcs().begin()->second;
    world.advanceTick({
        equipSword(world, player),
        {player, DropCommand{2, 1, state.inventory.revision() + 1, 1}},
        {player, AttackNpcCommand{3, npc.ref}},
    });
    REQUIRE(world.visibleGroundItems(player).size() == 1);
    const auto manualDrop = world.visibleGroundItems(player)[0].id;
    world.advanceTick();
    world.advanceTick();
    CHECK(npc.phase == LifePhase::WaitingRespawn);
    CHECK(npc.pendingLoot.has_value());
    REQUIRE(world.visibleGroundItems(player).size() == 1);
    CHECK(world.visibleGroundItems(player)[0].id == manualDrop);

    world.advanceTick();
    CHECK(npc.phase == LifePhase::Alive);
    CHECK_FALSE(npc.pendingLoot);
    const auto loot = world.visibleGroundItems(player);
    REQUIRE(loot.size() == 1);
    CHECK(loot[0].id != manualDrop);
    CHECK(loot[0].stack == ItemStack{Bones, 1});
    CHECK(loot[0].tile == TilePosition{10, 10, 0});
    world.advanceTick();
    REQUIRE(world.visibleGroundItems(player).size() == 1);
    CHECK(world.visibleGroundItems(player)[0].id == loot[0].id);
    CHECK(state.skills.experience(Skill::Attack) == 40);
}

TEST_CASE("The authored Oakwatch profile supports wielding, fighting, earning XP and taking Bones")
{
    using namespace eld::app::oakwatch::melee;
    GameplayContent content;
    eld::elserver::addOakwatchMeleeContent(content);
    eld::world::World spatial;
    constexpr auto width = eld::world::World::RegionSize;
    spatial.insertRegion({
        12850,
        eld::world::Terrain({3200, 3200}, width, width, 1, std::vector<float>((width + 1) * (width + 1)),
                            std::vector<eld::world::Tile>(width * width)),
        {}
    });
    const TilePosition standing{GoblinHome.x + 1, GoblinHome.y, GoblinHome.plane};
    GameWorld world(std::move(spatial), {standing}, 1, std::move(content), oneDamage());
    const auto player = world.join().value();
    const auto& npc = world.npcs().begin()->second;
    const auto& state = world.players().at(player);
    world.advanceTick({equipSword(world, player), {player, AttackNpcCommand{2, npc.ref}}});
    REQUIRE(state.equipment.weapon() == ItemStack{Sword, 1});
    for (int i = 0; i < 20 && world.visibleGroundItems(player).empty(); ++i) {
        world.advanceTick();
    }
    REQUIRE(world.visibleGroundItems(player).size() == 1);
    CHECK(npc.phase == LifePhase::WaitingRespawn);
    CHECK(state.health.current == 6);
    CHECK(state.skills.experience(Skill::Attack) == 200);
    CHECK(state.skills.experience(Skill::Hitpoints) == 11'605);

    const auto pile = world.visibleGroundItems(player)[0].id;
    CHECK(reported(world.advanceTick({{player, TakeCommand{3, pile}}}),
        player, 3, OutcomePhase::Terminal, OutcomeCode::Completed));
    CHECK(quantity(state.inventory, ItemId{eld::app::oakwatch::melee::Bones}) == 1);
    CHECK(world.visibleGroundItems(player).empty());
}
