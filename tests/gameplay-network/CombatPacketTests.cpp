#include <stdexcept>

#include <catch2/catch_test_macros.hpp>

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
