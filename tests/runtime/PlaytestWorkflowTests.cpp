#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <optional>
#include <vector>

#include "PlaytestControl.h"
#include "PacketDecoder.h"
#include "app/GameplayContentLoader.h"
#include "app/GameplayGateway.h"
#include "app/ServerWorld.h"
#include "apps/content/ContentJson.h"
#include "protocol/GameplayTiming.h"

namespace {
using namespace eld;
using Json = nlohmann::json;

// The client and server exchange encoded packets in memory on an open region.
struct GuardianPlaytest {
    app::content::ProjectContent project = app::content::load(app::content::defaultDirectory(), "eldoria", "melee");
    Json profile = app::content::readJson(project.gameplay);
    world::World region;
    std::optional<game::GameWorld> simulation;
    game::PlayerId player{};
    std::uint32_t sequence = 0;
    protocol::GameplayTickDecoder decoder;
    elserver::GameplayIngress ingress;
    client::playtest::EventLog history;
    protocol::GameplayTick tick;

    GuardianPlaytest() {
        project.placements.clear();
        project.npcs.push_back({2, 2266, 2197, 2198, 2199});
        profile["npc_spawns"].push_back({{"npc",2}, {"tile",{3241,3232,0}}});
        region.insertRegion(world::Region(12850));
    }

    void start(game::GameWorld::RandomRoll roll = {}) {
        auto rules = elserver::loadGameplayContent(project, region, profile);
        const auto spawn = elserver::playtestSpawnNearNpc(region, rules, 2);
        if (roll) {
            simulation.emplace(region, std::vector{spawn}, 1, std::move(rules), std::move(roll));
        } else {
            simulation.emplace(elserver::makePlaytestWorld(region, std::move(rules), project, spawn));
        }
        player = simulation->join().value();
        advance();
    }

    void advance() {
        const auto replies = elserver::advanceGameplayTick(*simulation, ingress.take());
        const auto view = elserver::makeGameplayView(*simulation, player, replies, project.compatibilityId);
        protocol::PacketDecoder frames;
        frames.append(protocol::encodeGameplayTick(view));
        std::optional<protocol::GameplayTick> received;
        while (auto packet = frames.next()) received = decoder.accept(*packet);
        REQUIRE(received);
        REQUIRE_FALSE(frames.hasPendingBytes());
        tick = std::move(*received);
        history.record(tick);
    }

    Json inspect() const {
        return client::playtest::inspect(tick, project, region, history, 0, 3);
    }

    void send(const Json& input) {
        const auto action = client::playtest::resolveAction(input, tick, project, 0);
        auto request = client::toGameplayRequest(std::get<client::GameplayIntent>(action));
        protocol::setCommandSequence(request, ++sequence);
        protocol::PacketDecoder frames;
        frames.append(protocol::encode(request));
        const auto packet = frames.next();
        REQUIRE(packet);
        REQUIRE_FALSE(frames.hasPendingBytes());
        REQUIRE(ingress.enqueue(player, protocol::decodeGameplayRequest(*packet)) ==
                elserver::GameplayIngress::Result::Enqueued);
        advance();
    }
};
}

TEST_CASE_METHOD(GuardianPlaytest, "Playtest recovers from an unarmed attack and observes the guardian fight back",
                 "[playtest][gameplay]")
{
    profile["npcs"].push_back({{"id",2}, {"health",150}, {"max_hit",8}, {"attack_roll",1600},
                               {"leash",8}, {"attack_ticks",4}});
    start();
    auto state = inspect();
    const auto guardian = state.at("npcs").at(0);
    REQUIRE(guardian.at("native") == 2266);
    CHECK(guardian.at("hp") == 150);
    const Json attack{{"action","attack"}, {"npc",guardian.at("npc")},
                      {"generation",guardian.at("generation")}};

    send({{"action","drop"}, {"slot",0}, {"quantity",1}, {"inventory_revision",state.at("inventory_revision")}});
    state = inspect();
    REQUIRE(state.at("inventory").size() == 1);
    REQUIRE(state.at("ground_items").size() == 1);
    send({{"action","loot"}, {"pile",state.at("ground_items").at(0).at("pile")}});
    state = inspect();
    REQUIRE(state.at("inventory").size() == 2);
    REQUIRE(state.at("ground_items").empty());

    send(attack);
    state = inspect();
    CHECK(state.at("events").back().at("sequence") == sequence);
    CHECK(state.at("events").back().at("outcome") == "weapon_required");
    const auto& weapon = state.at("inventory").at(1);
    REQUIRE(weapon.at("can_equip") == true);
    send({{"action","equip"}, {"slot",weapon.at("slot")}, {"inventory_revision",state.at("inventory_revision")},
          {"equipment_revision",state.at("equipment_revision")}});
    state = inspect();
    REQUIRE(state.at("equipment").at(0).at("native") == 1277);
    send(attack);
    state = inspect();
    const auto& swing = state.at("events").back();
    REQUIRE(swing.at("type") == "swing");
    CHECK(swing.at("target").at("id") == guardian.at("npc"));
    CHECK(swing.at("target").at("kind") == "npc");
    CHECK(swing.at("weapon") == 5);
    CHECK(swing.at("hp_after") == state.at("npcs").at(0).at("hp"));

    // Neither a miss nor a zero-damage attack makes this test flaky.
    for (int i = 0; i < 4; ++i) advance();
    state = inspect();
    const auto& retaliation = state.at("events").back();
    REQUIRE(retaliation.at("type") == "swing");
    CHECK(retaliation.at("attacker").at("kind") == "npc");
    CHECK(retaliation.at("target").at("id") == player);
    CHECK(retaliation.at("hp_after") == state.at("player").at("hp"));
}

TEST_CASE_METHOD(GuardianPlaytest, "Playtest requires matching equipment and attack bindings for a second weapon",
                 "[playtest][gameplay][equipment]")
{
    using Catch::Matchers::ContainsSubstring;
    profile["npcs"].push_back({{"id",2}, {"health",4}});
    profile["items"].push_back({{"id",7}});
    project.items.push_back({7, 8600, false, true, 401});
    CHECK_THROWS_WITH(elserver::loadGameplayContent(project, region, profile),
                      ContainsSubstring("Missing equipment rules for melee weapon 7"));

    profile["equipment"].push_back({{"item",7}, {"required_attack",1}, {"attack_ticks",5}});
    REQUIRE_NOTHROW(elserver::loadGameplayContent(project, region, profile));
    project.items.back().attack.reset();
    CHECK_THROWS_WITH(elserver::loadGameplayContent(project, region, profile),
                      ContainsSubstring("Missing melee attack sequence for equipment item 7"));
}

TEST_CASE_METHOD(GuardianPlaytest, "Playtest equips a dropped hammer and hits the respawned guardian harder",
                 "[playtest][gameplay][equipment]")
{
    constexpr int hammerTicks = 5, deathTicks = 2, respawnTicks = 8;
    project.items.push_back({7, 8600, false, true, 401});
    profile["items"].push_back({{"id",7}});
    profile["equipment"].push_back({{"item",7}, {"required_attack",1}, {"stab_attack",20},
                                    {"melee_strength",128}, {"attack_ticks",hammerTicks}});
    profile["npcs"].push_back({{"id",2}, {"health",4}, {"death_ticks",deathTicks}, {"respawn_ticks",respawnTicks},
                               {"loot",{{"item",7}, {"quantity",1}}}});
    // Roll both attack and defence at their maximum. Both weapons beat this
    // Guardian's defence, so the resulting swings show their actual max hits.
    start([](std::uint32_t upperExclusive) { return upperExclusive - 1; });
    auto state = inspect();
    const auto guardian = state.at("npcs").at(0);
    const Json attack{{"action","attack"}, {"npc",guardian.at("npc")},
                      {"generation",guardian.at("generation")}};
    const auto equip = [&](const Json& stack) {
        REQUIRE(stack.at("can_equip") == true);
        send({{"action","equip"}, {"slot",stack.at("slot")}, {"inventory_revision",state.at("inventory_revision")},
              {"equipment_revision",state.at("equipment_revision")}});
    };
    equip(state.at("inventory").at(1));
    state = inspect();
    REQUIRE(state.at("equipment").at(0).at("native") == 1277);
    CHECK(state.at("equipment").at(0).at("attack_sequence") == 386);
    send(attack);
    const auto swordSwing = inspect().at("events").back();
    REQUIRE(swordSwing.at("weapon") == 5);
    REQUIRE(swordSwing.at("damage") == 1);

    constexpr auto steps = app::ClassicGameplayTick / app::PlayerRunStep;
    // Three more sword swings at the default four-tick attack interval.
    for (int i = 0; i < 3 * 4 * steps; ++i) advance();
    REQUIRE(inspect().at("events").back().at("phase") == "dying");
    REQUIRE(tick.groundItems.empty());
    for (int i = 0; i < deathTicks * steps; ++i) advance();
    state = inspect();
    REQUIRE(state.at("npcs").empty());
    REQUIRE(state.at("events").back().at("phase") == "waiting_respawn");
    const auto waitingSince = tick.world.tick;
    REQUIRE(state.at("ground_items").size() == 1);
    const auto& drop = state.at("ground_items").at(0);
    CHECK(drop.at("item") == 7);
    CHECK(drop.at("native") == 8600);
    CHECK(drop.at("ground_model") == true);
    CHECK(drop.at("quantity") == 1);
    send({{"action","loot"}, {"pile",drop.at("pile")}});
    state = inspect();
    REQUIRE(state.at("ground_items").empty());
    REQUIRE(state.at("inventory").at(1).at("item") == 7);
    equip(state.at("inventory").at(1));
    state = inspect();
    REQUIRE(state.at("player").at("weapon") == 7);
    CHECK(state.at("equipment").at(0).at("native") == 8600);
    CHECK(state.at("equipment").at(0).at("attack_sequence") == 401);
    CHECK(state.at("inventory").size() == 2);
    CHECK(state.at("inventory").at(1).at("native") == 1277);

    // Pickup and equip consumed two server steps during the respawn delay.
    for (int i = 2; i < respawnTicks * steps; ++i) advance();
    REQUIRE(tick.world.tick == waitingSince + respawnTicks * steps);
    CHECK(inspect().at("events").back().at("tick") == tick.world.tick);
    const auto respawn = inspect().at("npcs").at(0);
    REQUIRE(respawn.at("npc") == guardian.at("npc"));
    REQUIRE(respawn.at("phase") == "alive");
    REQUIRE(respawn.at("generation") != guardian.at("generation"));
    REQUIRE(respawn.at("hp") == 4);
    CHECK_THROWS_AS(send(attack), std::invalid_argument);
    send({{"action","attack"}, {"npc",respawn.at("npc")}, {"generation",respawn.at("generation")}});
    const auto hammerSwing = inspect().at("events").back();
    REQUIRE(hammerSwing.at("type") == "swing");
    CHECK(hammerSwing.at("target").at("generation") == respawn.at("generation"));
    CHECK(hammerSwing.at("weapon") == 7);
    CHECK(hammerSwing.at("damage") == 3);
    CHECK(hammerSwing.at("hp_after") == 1);
    for (int i = 0; i < hammerTicks * steps; ++i) advance();
    state = inspect();
    CHECK(state.at("events").back().at("phase") == "dying");
    CHECK(state.at("events").back().at("tick") == tick.world.tick);
    CHECK(state.at("npcs").at(0).at("hp") == 0);
}
