#include <array>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "GameplayTick.h"
#include "HelloPackets.h"
#include "Opcodes.h"
#include "PacketDecoder.h"

namespace
{
    using namespace eld::protocol;

    Packet unpack(const std::vector<std::uint8_t>& frame)
    {
        PacketDecoder decoder;
        decoder.append(frame);
        auto packet = decoder.next();
        REQUIRE(packet);
        CHECK_FALSE(decoder.hasPendingBytes());
        return std::move(*packet);
    }

    GameplayTick view()
    {
        GameplayTick tick;
        tick.world.tick = 9;
        tick.world.players = {{2, {3232, 3232, 0}, Facing::North}};
        tick.owner.tick = 9;
        tick.owner.playerId = 2;
        tick.owner.inventoryRevision = 0x1'4050'6070ULL;
        tick.owner.inventory[0] = ItemStackState{1, 1};
        tick.owner.inventory[27] = ItemStackState{9, 13};
        tick.owner.woodcuttingExperience = 998;
        tick.owner.woodcuttingLevel = 9;
        tick.owner.action = {ActionKind::Chop, ActionPhase::Working, 2};
        tick.actors.tick = 9;
        tick.actors.entries = {{2, ActorPoseKind::Chop, ChopPose{2, 1, 8}}};
        tick.objects = {{{1, 0x2'4050'6070ULL}, 3, "oaktree-west",
                         {3232, 3233, 0}, 2, 1, ObjectStage::Depleted}};
        tick.groundItems = {{7, {9, 5}, {3232, 3232, 0}}};
        return tick;
    }
}

TEST_CASE("Woodcutting intents encode exact identity and revision fields")
{
    const ChopRequest chop{1, {0x789abcde, 0xfedcba9876543210ULL}};
    CHECK(encode(chop) == std::vector<std::uint8_t>{
        0, 16, 4, 0, 0, 0, 1, 0x78, 0x9a, 0xbc, 0xde,
        0xfe, 0xdc, 0xba, 0x98, 0x76, 0x54, 0x32, 0x10});
    CHECK(std::get<ChopRequest>(decodeGameplayRequest(unpack(encode(chop)))) == chop);

    const TakeRequest take{2, 0x11223344};
    CHECK(std::get<TakeRequest>(decodeGameplayRequest(unpack(encode(take)))) == take);
    const DropRequest drop{3, 27, 0x5'0403'0201ULL, 50};
    CHECK(encode(drop) == std::vector<std::uint8_t>{
        0, 17, 6, 0, 0, 0, 3, 27, 0, 0, 0, 5, 4, 3, 2, 1, 0, 0, 0, 50});
    CHECK(std::get<DropRequest>(decodeGameplayRequest(unpack(encode(drop)))) == drop);
    const CancelActionRequest cancel{4, 1};
    CHECK(std::get<CancelActionRequest>(decodeGameplayRequest(unpack(encode(cancel)))) == cancel);

    GameplayRequest walk = WalkRequest{5, {3232, 3232, 0}, {{-1, 1}}};
    CHECK(commandSequence(decodeGameplayRequest(unpack(encode(walk)))) == 5);
    setCommandSequence(walk, 6);
    CHECK(commandSequence(walk) == 6);
    CHECK(decodeContentHello(unpack(encode(ContentHello{7}))).compatibilityId == 7);

    auto malformed = unpack(encode(chop));
    malformed.payload.push_back(0);
    CHECK_THROWS(decodeChopRequest(malformed));
    malformed = unpack(encode(take));
    malformed.payload.resize(4);
    CHECK_THROWS(decodeTakeRequest(malformed));
    CHECK_THROWS(encode(DropRequest{3, 0, 0, 0}));
    CHECK_THROWS(encode(CancelActionRequest{4, 0}));
    CHECK_THROWS(encode(ContentHello{}));
    CHECK(decodeJoinRefusal(unpack(encode(JoinRefusal::IncompatibleContent))) ==
        JoinRefusal::IncompatibleContent);
    CHECK_THROWS(encode(static_cast<JoinRefusal>(2)));
    CHECK_THROWS(decodeJoinRefusal(Packet{static_cast<std::uint8_t>(ServerOpcode::JoinRefusal), {2}}));
}

TEST_CASE("Gameplay ticks assemble visibility pages and private state atomically")
{
    auto tick = view();
    tick.objects.clear();
    for (std::uint32_t id = 1; id <= 75; ++id) {
        tick.objects.push_back({{id, id}, 1, std::string(100, 'a'), {0, 0, 0}});
    }
    tick.events = {
        CommandReceipt{9, 1, OutcomeCode::StaleTarget},
        CommandReceipt{9, 3, OutcomeCode::AlreadyActive, 2},
        ActionOutcome{9, 2, OutcomeCode::Completed}
    };

    PacketDecoder packets;
    packets.append(encodeGameplayTick(tick));
    GameplayTickDecoder decoder;
    int objectPages = 0;
    bool completed = false;
    while (auto packet = packets.next()) {
        if (packet->opcode == static_cast<std::uint8_t>(ServerOpcode::VisibleObjects)) {
            ++objectPages;
        }
        if (auto result = decoder.accept(*packet)) {
            REQUIRE(packet->opcode == static_cast<std::uint8_t>(ServerOpcode::TickComplete));
            CHECK(result->world.players == tick.world.players);
            CHECK(result->owner.inventory == tick.owner.inventory);
            CHECK(result->owner.inventoryRevision == tick.owner.inventoryRevision);
            CHECK(result->owner.woodcuttingExperience == tick.owner.woodcuttingExperience);
            CHECK(result->owner.action == tick.owner.action);
            CHECK(result->actors.entries == tick.actors.entries);
            CHECK(result->objects == tick.objects);
            CHECK(result->groundItems == tick.groundItems);
            CHECK(result->events == tick.events);
            completed = true;
        }
    }
    CHECK(completed);
    CHECK(objectPages >= 2);
}

TEST_CASE("Gameplay state rejects inconsistent ticks, page counts, poses, and budgets")
{
    auto tick = view();
    GameplayTickDecoder assembler;
    auto invalid = unpack(encode(tick.owner));
    invalid.payload[24] = 1;  // A partial empty slot is invalid.
    CHECK_THROWS(decodeOwnerState(invalid));

    auto wrongOwner = tick;
    wrongOwner.owner.playerId = 7;
    CHECK_THROWS(encodeGameplayTick(wrongOwner));
    GameplayTickDecoder wrongOwnerDecoder;
    CHECK_FALSE(wrongOwnerDecoder.accept(unpack(encode(tick.world))));
    CHECK_THROWS(wrongOwnerDecoder.accept(unpack(encode(wrongOwner.owner))));

    auto invalidPose = unpack(encode(tick.actors));
    invalidPose.payload.back() = 10;
    CHECK_THROWS(decodeActorPoses(invalidPose));

    REQUIRE_FALSE(assembler.accept(unpack(encode(tick.world))));
    REQUIRE_FALSE(assembler.accept(unpack(encode(tick.owner))));
    REQUIRE_FALSE(assembler.accept(unpack(encode(tick.actors))));
    CHECK_THROWS(assembler.accept(unpack(encode(VisibleObjects{9, 1, 2, tick.objects}))));
    CHECK_THROWS(assembler.accept(unpack(encode(VisibleObjects{8, 0, 1, tick.objects}))));
    CHECK_THROWS(assembler.accept(unpack(encode(TickComplete{9}))));

    auto bogusCount = unpack(encode(VisibleGroundItems{9, 0, 1, tick.groundItems}));
    bogusCount.payload[8] = 0xff;
    CHECK_THROWS(decodeVisibleGroundItems(bogusCount));

    for (std::uint32_t id = 2; id <= 120; ++id) {
        tick.objects.push_back({{id, 0}, 1, std::string(128, 'x'), {0, 0, 0}});
    }
    CHECK_THROWS(encodeGameplayTick(tick));
}

TEST_CASE("Gameplay view coalescing preserves every outcome and state transition")
{
    const auto earlier = view();
    auto later = earlier;
    ++later.world.tick;
    ++later.owner.tick;
    ++later.actors.tick;
    CHECK(sameGameplayState(earlier, later));

    SECTION("An outcome stays in order even if state matches") {
        later.events.push_back(CommandReceipt{10, 1, OutcomeCode::Duplicate});
    }
    SECTION("Depletion and respawn change the view") {
        later.objects[0].stage = ObjectStage::Ready;
    }
    SECTION("A changed chop pose begins a new animation") {
        later.actors.entries[0].chop->startTick = 10;
    }
    SECTION("Inventory revisions remain visible even after reverting quantities") {
        ++later.owner.inventoryRevision;
    }
    SECTION("Removing a pile changes the view") {
        later.groundItems.clear();
    }
    CHECK_FALSE(sameGameplayState(earlier, later));
}
