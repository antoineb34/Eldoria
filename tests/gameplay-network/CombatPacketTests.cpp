#include <algorithm>
#include <stdexcept>
#include <tuple>

#include <catch2/catch_test_macros.hpp>

#include "../support/legacy_gameplay/OakwatchWoodcutting.h"
#include "../support/legacy_gameplay/StarterFiremaking.h"
#include "../support/legacy_gameplay/StarterMining.h"
#include "../runtime/GameplayFixture.h"
#include "../support/legacy_gameplay/OakwatchMeleeContent.h"
#include "app/GameplayGateway.h"
#include "GameplayTick.h"
#include "Opcodes.h"
#include "PacketDecoder.h"

namespace
{
    using namespace eld::protocol;

    Packet unpack(const std::vector<std::uint8_t>& frame)
    {
        PacketDecoder packets;
        packets.append(frame);
        auto packet = packets.next();
        REQUIRE(packet);
        return std::move(*packet);
    }

    std::optional<GameplayTick> decodeTick(GameplayTickDecoder& decoder, const GameplayTick& input)
    {
        PacketDecoder packets;
        packets.append(encodeGameplayTick(input));
        while (auto packet = packets.next()) {
            auto tick = decoder.accept(*packet);
            if (tick) {
                CHECK(packet->opcode == static_cast<std::uint8_t>(ServerOpcode::TickComplete));
                CHECK_FALSE(packets.hasPendingBytes());
                return tick;
            }
        }
        return {};
    }

    GameplayTick fixture(std::uint32_t tick = 10)
    {
        GameplayTick result;
        result.world.tick = result.owner.tick = result.actors.tick = tick;
        result.world.players = {{1, {3232, 3232, 0}}, {2, {3231, 3232, 0}}};
        result.owner.playerId = 1;
        result.owner.action = {ActionKind::Attack, ActionPhase::Working, 1};
        result.actors.entries = {{1}, {2}};
        auto& combat = result.combat.emplace();
        combat.owner.playerId = 1;
        combat.owner.equipmentRevision = 0x100000005ULL;
        combat.owner.equipment[static_cast<std::size_t>(EquipmentSlot::Weapon)] = ItemStackState{5, 1};
        combat.owner.health = {9, 10};
        combat.owner.attack = {999, 2};
        combat.players = {{1, 12, 5, {9, 10}}, {2, 1, 0, {10, 10}}};
        combat.npcs = {{{7, 25}, 1, {3233, 3232, 0}, Facing::West, 1, {1, 5}}};
        return result;
    }
}

TEST_CASE("Melee requests keep both revisions and an exact NPC life reference")
{
    const EquipRequest equip{4, 2, 0x103040506ULL, 0x1122334455667788ULL};
    CHECK(encode(equip) == std::vector<std::uint8_t>{
        0, 21, 8, 0, 0, 0, 4, 2,
        0, 0, 0, 1, 3, 4, 5, 6, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88});
    CHECK(std::get<EquipRequest>(decodeGameplayRequest(unpack(encode(equip)))) == equip);
    const UnequipRequest unequip{5, EquipmentSlot::Weapon, 0x103040507ULL, 0x1122334455667789ULL};
    CHECK(std::get<UnequipRequest>(decodeGameplayRequest(unpack(encode(unequip)))) == unequip);
    const AttackNpcRequest attack{6, {10, 0x12345678}};
    CHECK(std::get<AttackNpcRequest>(decodeGameplayRequest(unpack(encode(attack)))) == attack);

    auto wrongGeneration = unpack(encode(attack));
    for (auto index : {8, 9, 10, 11}) {
        wrongGeneration.payload[index] = 0;
    }
    CHECK_THROWS(decodeAttackNpcRequest(wrongGeneration));
    auto trailing = unpack(encode(equip));
    trailing.payload.push_back(0);
    CHECK_THROWS(decodeEquipRequest(trailing));
}

TEST_CASE("Combat ticks keep private equipment, public life state and ordered resolved swings")
{
    GameplayTickDecoder decoder;
    auto tick = fixture();
    const CombatActorRef player{CombatActorKind::Player, 1, 12};
    const CombatActorRef goblin{CombatActorKind::Npc, 7, 25};
    tick.events = {CommandReceipt{10, 2, OutcomeCode::StaleEquipment}};
    tick.combatEvents = {
        MeleeSwing{10, 40, player, goblin, 5, false, 0, 5},
        MeleeSwing{10, 41, goblin, player, 0, true, 0, 9},
        MeleeSwing{10, 42, player, goblin, 5, true, 5, 0},
        LifeChanged{10, goblin, LifePhase::Dying, {3233, 3232, 0}}
    };
    tick.combat->npcs[0].health.current = 0;
    tick.combat->npcs[0].phase = LifePhase::Dying;
    const auto died = decodeTick(decoder, tick);
    REQUIRE(died);
    CHECK(died->combat == tick.combat);
    CHECK(died->combatEvents == tick.combatEvents);
    CHECK(died->events == tick.events);

    auto returned = fixture(11);
    returned.combat->npcs[0].ref.generation = 26;
    returned.combatEvents = {LifeChanged{
        11, {CombatActorKind::Npc, 7, 26}, LifePhase::Alive, {3233, 3232, 0}}};
    const auto resumed = decodeTick(decoder, returned);
    REQUIRE(resumed);
    CHECK(resumed->combatEvents == returned.combatEvents);
    CHECK(resumed->combat->npcs[0].ref == NpcRef{7, 26});
    CHECK_FALSE(sameGameplayState(*died, *resumed));

    auto replay = fixture(12);
    replay.combatEvents = {MeleeSwing{12, 42, player, goblin, 5, true, 1, 3}};
    CHECK_THROWS(decodeTick(decoder, replay));
}

TEST_CASE("Combat tick validation rejects wrong ownership, invalid life and malformed events")
{
    auto tick = fixture();
    SECTION("Owner state must match its private recipient") {
        tick.combat->owner.playerId = 2;
    }
    SECTION("NPC life generation may not be zero") {
        tick.combat->npcs[0].ref.generation = 0;
    }
    SECTION("A dying NPC cannot have positive health") {
        tick.combat->npcs[0].phase = LifePhase::Dying;
    }
    SECTION("An accuracy miss cannot apply damage") {
        tick.combatEvents.emplace_back(MeleeSwing{10, 1, {CombatActorKind::Player, 1, 12},
            {CombatActorKind::Npc, 7, 25}, 5, false, 1, 0});
    }
    CHECK_THROWS(encodeGameplayTick(tick));
}

TEST_CASE("A busy melee tick fits the frame budget without discarding combat events")
{
    auto tick = fixture();
    for (std::uint32_t sequence = 1; sequence <= 8; ++sequence) {
        tick.events.emplace_back(CommandReceipt{10, sequence, OutcomeCode::Accepted});
        tick.events.emplace_back(ActionOutcome{10, sequence, OutcomeCode::Replaced});
    }
    for (std::uint64_t serial = 1; serial <= 125; ++serial) {
        tick.combatEvents.emplace_back(MeleeSwing{10, serial, {CombatActorKind::Player, 1, 12},
            {CombatActorKind::Npc, 7, 25}, 5, true, 0, 5});
    }
    const auto encoded = encodeGameplayTick(tick);
    CHECK(encoded.size() < MaxGameplayTickBytes);
    PacketDecoder frames;
    frames.append(encoded);
    std::size_t pages = 0;
    std::size_t frameCount = 0;
    while (const auto packet = frames.next()) {
        ++frameCount;
        if (packet->opcode == static_cast<std::uint8_t>(ServerOpcode::CombatEvents)) {
            ++pages;
        }
    }
    CHECK(frameCount <= MaxGameplayTickFrames);
    CHECK(pages == 2);
    GameplayTickDecoder decoder;
    const auto result = decodeTick(decoder, tick);
    REQUIRE(result);
    CHECK(result->combatEvents == tick.combatEvents);
    tick.combatEvents.clear();
    tick.events.clear();
    CHECK(sameGameplayState(tick, tick));
    const auto stable = tick;
    ++tick.combat->owner.equipmentRevision;
    CHECK_FALSE(sameGameplayState(tick, stable));
}

TEST_CASE("An incomplete combat tick cannot publish a partial melee result")
{
    PacketDecoder packets;
    packets.append(encodeGameplayTick(fixture()));
    GameplayTickDecoder decoder;
    while (auto packet = packets.next()) {
        switch (static_cast<ServerOpcode>(packet->opcode)) {
            case ServerOpcode::CombatEvents:
                break;
            case ServerOpcode::TickComplete:
                CHECK_THROWS(decoder.accept(*packet));
                break;
            default:
                CHECK_FALSE(decoder.accept(*packet));
                break;
        }
    }
}

TEST_CASE("Skilling draft snapshot is mandatory only for its negotiated profile", "[skilling-transport]")
{
    auto tick = fixture();
    GameplayTickDecoder draft(true);
    CHECK_THROWS(decodeTick(draft, tick));

    auto& skill = tick.skilling.emplace();
    skill.ownerId = 1;
    skill.miningExperience = 175;
    skill.firemakingExperience = 400;
    skill.rocks.push_back({{3, 0x100000001ULL}, 1, {3230, 3230, 0},
        1, 1, ObjectStage::Depleted, "copper"});
    skill.poses.push_back({2, WorkKind::Mine, 4, 1265, 9});
    skill.fires.push_back({7, {3231, 3232, 0}, 8, 0x100000004ULL});

    GameplayTickDecoder legacy;
    CHECK_THROWS(decodeTick(legacy, tick));
    GameplayTickDecoder matching(true);
    const auto result = decodeTick(matching, tick);
    REQUIRE(result);
    CHECK(result->skilling == tick.skilling);
    auto changed = tick;
    changed.skilling->firemakingExperience += 400;
    CHECK_FALSE(sameGameplayState(tick, changed));

    auto frame = unpack(encodeSkillingView(10, skill));
    frame.payload.pop_back();
    CHECK_THROWS(decodeSkillingView(frame));
    skill.fires.front().tile.plane = 1;
    CHECK_THROWS(encodeGameplayTick(tick));
    skill.fires.front().tile.plane = 0;
    skill.ownerId = 2;
    CHECK_THROWS(encodeGameplayTick(tick));
}

TEST_CASE("Skilling paired complete ticks publish one Copper and fire lifecycle and award Ashes once",
          "[skilling-offline]")
{
    namespace game = eld::game;
    namespace starter = eld::app::starter;
    using eld::elserver::ReceivedCommand;
    const eld::world::TilePosition rockTile{8, 8, 0};
    const eld::world::TilePosition fireTile{9, 9, 0};
    game::GameplayContent content;
    starter::addMining(content);
    starter::addFiremaking(content, {fireTile});
    content.startingItems.push_back({starter::OrdinaryLogs, 2});
    // This synthetic world only contains the reference rock.
    content.rockSpawns.resize(1);
    content.rockSpawns.front().anchor = rockTile;
    auto spatial = game::test::spatialWorld(content);
    spatial.regionAt(rockTile)->collision.blockTile(rockTile);
    game::GameWorld world(std::move(spatial), {{8, 7, 0}, {9, 8, 0}}, 2,
        std::move(content), [](std::uint32_t) { return 0u; });
    const auto actor = world.join().value();
    const auto observer = world.join().value();
    GameplayTickDecoder actorDecoder(true);
    GameplayTickDecoder observerDecoder(true);

    const auto step = [&](std::vector<ReceivedCommand> commands = {}) {
        const auto events = eld::elserver::advanceGameplayTick(world, commands);
        auto first = decodeTick(actorDecoder,
            eld::elserver::makeGameplayView(world, actor, events, SkillingDraftContentId));
        auto second = decodeTick(observerDecoder,
            eld::elserver::makeGameplayView(world, observer, events, SkillingDraftContentId));
        REQUIRE(first);
        REQUIRE(second);
        REQUIRE(first->skilling);
        REQUIRE(second->skilling);
        CHECK(first->skilling->ownerId == actor);
        CHECK(second->skilling->ownerId == observer);
        CHECK(first->owner.playerId == actor);
        CHECK(second->owner.playerId == observer);
        return std::pair{std::move(*first), std::move(*second)};
    };

    const auto [initialActor, initialObserver] = step();
    REQUIRE(initialActor.skilling->rocks.size() == 1);
    const auto rock = initialActor.skilling->rocks.front();
    CHECK(initialActor.skilling->rocks == initialObserver.skilling->rocks);
    CHECK(rock.stage == ObjectStage::Ready);
    CHECK(rock.placementKey == "varrock-southeast-copper");
    auto [first, second] = step({{actor, GameplayRequest{MineRequest{1, rock.ref}}}});
    const auto miningTick = world.tick();
    CHECK(first.events == std::vector<GameplayEvent>{CommandReceipt{miningTick, 1, OutcomeCode::Accepted}});
    CHECK(second.events.empty());
    while (world.tick() < miningTick + 8) {
        std::tie(first, second) = step();
    }
    auto depleted = rock;
    ++depleted.ref.revision;
    depleted.stage = ObjectStage::Depleted;
    CHECK(first.skilling->rocks == std::vector<RockState>{depleted});
    CHECK(second.skilling->rocks == first.skilling->rocks);
    CHECK(first.skilling->miningExperience == 175);
    CHECK(second.skilling->miningExperience == 0);
    auto rewardedBag = initialActor.owner.inventory;
    REQUIRE_FALSE(rewardedBag[4]);
    rewardedBag[4] = ItemStackState{static_cast<std::uint32_t>(starter::CopperOre), 1};
    CHECK(first.owner.inventory == rewardedBag);
    CHECK(first.owner.inventoryRevision == initialActor.owner.inventoryRevision + 1);
    CHECK(second.owner.inventory == initialObserver.owner.inventory);
    CHECK(second.owner.inventoryRevision == initialObserver.owner.inventoryRevision);
    while (world.tick() < miningTick + 12) {
        std::tie(first, second) = step();
    }
    auto ready = rock;
    ready.ref.revision += 2;
    CHECK(first.skilling->rocks == std::vector<RockState>{ready});
    CHECK(second.skilling->rocks == first.skilling->rocks);

    std::tie(first, second) = step({
        {actor, GameplayRequest{WalkRequest{2, {8, 7, 0}, {{1, 0}, {0, 1}, {0, 1}}}}},
        {observer, GameplayRequest{WalkRequest{1, {9, 8, 0}, {{0, 1}}}}}
    });
    std::tie(first, second) = step();
    std::tie(first, second) = step();
    const auto atSite = [](const auto& state) { return state.tile == Tile{9, 9, 0}; };
    REQUIRE(std::ranges::all_of(first.world.players, atSite));
    const auto bagRevision = first.owner.inventoryRevision;
    std::tie(first, second) = step({{actor, GameplayRequest{LightLogRequest{3, 1, 2, bagRevision}}}});
    const auto ignitionTick = world.tick() + 4;
    CHECK(first.events == std::vector<GameplayEvent>{CommandReceipt{world.tick(), 3, OutcomeCode::Accepted}});
    CHECK(second.events.empty());
    while (world.tick() < ignitionTick) {
        std::tie(first, second) = step();
    }
    REQUIRE(first.skilling->fires.size() == 1);
    const auto fire = first.skilling->fires.front();
    CHECK(fire.tile == Tile{9, 9, 0});
    for (const auto* view : {&first, &second}) {
        const auto actorState = std::ranges::find(view->world.players, actor, &PlayerState::playerId);
        const auto observerState = std::ranges::find(view->world.players, observer, &PlayerState::playerId);
        REQUIRE(actorState != view->world.players.end());
        REQUIRE(observerState != view->world.players.end());
        CHECK(actorState->tile == Tile{8, 9, 0});
        CHECK(observerState->tile == fire.tile);
    }
    CHECK(fire.startTick == ignitionTick);
    REQUIRE(fire.expiryTick == ignitionTick + 100);
    CHECK(first.skilling->firemakingExperience == 400);
    CHECK(second.skilling->firemakingExperience == 0);
    rewardedBag[2].reset();
    CHECK(first.owner.inventory == rewardedBag);
    CHECK(first.owner.inventoryRevision == bagRevision + 1);
    CHECK(second.owner.inventory == initialObserver.owner.inventory);
    while (world.tick() < fire.expiryTick) {
        CHECK(first.skilling->fires == std::vector<FireState>{fire});
        CHECK(second.skilling->fires == first.skilling->fires);
        CHECK(first.groundItems.empty());
        CHECK(second.groundItems.empty());
        std::tie(first, second) = step();
    }
    CHECK(first.skilling->fires.empty());
    CHECK(second.skilling->fires.empty());
    REQUIRE(first.groundItems.size() == 1);
    CHECK(second.groundItems == first.groundItems);
    const auto ash = first.groundItems.front();
    CHECK(ash.tile == fire.tile);
    CHECK(ash.stack == ItemStackState{static_cast<std::uint32_t>(starter::Ashes), 1});

    std::tie(first, second) = step({
        {observer, GameplayRequest{TakeRequest{2, ash.groundItemId}}},
        {actor, GameplayRequest{TakeRequest{4, ash.groundItemId}}}
    });
    const auto pickupTick = world.tick();
    CHECK(first.events == std::vector<GameplayEvent>{
        CommandReceipt{pickupTick, 4, OutcomeCode::Accepted},
        ActionOutcome{pickupTick, 4, OutcomeCode::TargetUnavailable}});
    CHECK(second.events == std::vector<GameplayEvent>{
        CommandReceipt{pickupTick, 2, OutcomeCode::Accepted},
        ActionOutcome{pickupTick, 2, OutcomeCode::Completed}});
    CHECK(first.groundItems.empty());
    CHECK(second.groundItems.empty());
    CHECK(first.owner.inventory == rewardedBag);
    CHECK(first.owner.inventoryRevision == bagRevision + 1);
    auto observerBag = initialObserver.owner.inventory;
    REQUIRE_FALSE(observerBag[4]);
    observerBag[4] = ash.stack;
    CHECK(second.owner.inventory == observerBag);
    CHECK(second.owner.inventoryRevision == initialObserver.owner.inventoryRevision + 1);
    CHECK(first.skilling->miningExperience == 175);
    CHECK(first.skilling->firemakingExperience == 400);
    CHECK(second.skilling->miningExperience == 0);
    CHECK(second.skilling->firemakingExperience == 0);
}

TEST_CASE("Private combined profile carries woodcutting, Goblin generations and Copper on both complete ticks")
{
    namespace game = eld::game;
    namespace starter = eld::app::starter;
    namespace oakwatch = eld::app::oakwatch;
    auto content = game::test::basicContent();
    // The standalone test coin ID is reused by the private Oakwatch sword.
    std::erase_if(content.items, [](const auto& item) { return item.id == game::test::Coins; });
    starter::addMining(content);
    starter::addFiremaking(content, {{9, 9, 0}});
    content.trees.front().product.item = starter::OrdinaryLogs;
    content.rockSpawns.resize(1);
    content.rockSpawns.front().anchor = {11, 8, 0};
    eld::elserver::addOakwatchMeleeContent(content);
    content.npcSpawns.front().home = {12, 8, 0};
    content.playerDeath.respawn = {8, 7, 0};

    auto spatial = game::test::spatialWorld(content);
    const auto rockTile = content.rockSpawns.front().anchor;
    spatial.regionAt(rockTile)->collision.blockTile(rockTile);
    game::GameWorld world(std::move(spatial), {{8, 7, 0}, {9, 8, 0}}, 2,
                         std::move(content), [](std::uint32_t) { return 0u; });
    const auto actor = world.join().value();
    const auto observer = world.join().value();
    auto events = eld::elserver::advanceGameplayTick(world, {});
    GameplayTickDecoder actorDecoder(hasSkillingContent(CombinedReviewContentId));
    GameplayTickDecoder observerDecoder(hasSkillingContent(CombinedReviewContentId));
    const auto first = decodeTick(actorDecoder,
        eld::elserver::makeGameplayView(world, actor, events, CombinedReviewContentId));
    const auto second = decodeTick(observerDecoder,
        eld::elserver::makeGameplayView(world, observer, events, CombinedReviewContentId));
    REQUIRE(first);
    REQUIRE(second);
    REQUIRE(first->skilling);
    REQUIRE(second->skilling);
    REQUIRE(first->combat);
    REQUIRE(second->combat);
    REQUIRE(first->objects.size() == 1);
    REQUIRE(first->skilling->rocks.size() == 1);
    REQUIRE(first->combat->npcs.size() == 1);
    CHECK(first->objects == second->objects);
    CHECK(first->skilling->rocks == second->skilling->rocks);
    CHECK(first->combat->npcs == second->combat->npcs);
    CHECK(first->combat->npcs.front().ref.generation > 0);
    CHECK(first->skilling->ownerId == actor);
    CHECK(second->skilling->ownerId == observer);
    CHECK(first->combat->owner.playerId == actor);
    CHECK(second->combat->owner.playerId == observer);
    CHECK(hasSkillingContent(SkillingDraftContentId));
    CHECK_FALSE(hasSkillingContent(oakwatch::CompatibilityId));
    CHECK_FALSE(hasSkillingContent(oakwatch::melee::CompatibilityId));
}
