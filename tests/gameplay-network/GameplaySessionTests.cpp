#include <algorithm>
#include <array>
#include <chrono>
#include <deque>
#include <iterator>
#include <string>
#include <tuple>

#include <catch2/catch_test_macros.hpp>

#include "../runtime/CombatFixture.h"
#include "../runtime/GameplayFixture.h"
#include "app/GameplayGateway.h"
#include "HelloPackets.h"
#include "PacketDecoder.h"
#include "ProtocolVersion.h"
#include "TcpServer.h"
#include "network/ClientSession.h"
#include "session/GameplayIngress.h"
#include "session/Session.h"

namespace
{
    using namespace std::chrono_literals;
    using asio::ip::tcp;
    using namespace eld::protocol;
    using eld::elserver::GameplayIngress;
    using eld::elserver::Session;

    constexpr std::uint32_t ContentId = 27;

    struct Host
    {
        asio::io_context io;
        GameplayIngress ingress;
        std::vector<std::shared_ptr<Session>> sessions;
        eld::network::TcpServer server{io, {asio::ip::address_v4::loopback(), 0},
            [this](auto transport) {
                sessions.push_back(Session::attach(std::move(transport), ingress, ContentId));
            }};

        Host()
        {
            server.start();
        }

        void runUntil(const auto& condition)
        {
            const auto deadline = std::chrono::steady_clock::now() + 2s;
            while (!condition() && std::chrono::steady_clock::now() < deadline) {
                io.run_for(10ms);
            }
            REQUIRE(condition());
        }
    };

    struct Peer
    {
        Host& host;
        tcp::socket socket{host.io};
        PacketDecoder decoder;
        std::deque<Packet> packets;
        bool disconnected = false;

        explicit Peer(Host& host) : host(host)
        {
            socket.connect({asio::ip::address_v4::loopback(), host.server.port()});
            socket.non_blocking(true);
            socket.set_option(tcp::no_delay(true));
        }

        void send(const auto& message)
        {
            const auto frame = encode(message);
            asio::write(socket, asio::buffer(frame));
        }

        void read()
        {
            if (disconnected) {
                return;
            }
            std::error_code error;
            std::array<std::uint8_t, 4096> buffer{};
            const auto size = socket.read_some(asio::buffer(buffer), error);
            if (error == asio::error::eof || error == asio::error::connection_reset) {
                disconnected = true;
                return;
            }
            if (error == asio::error::would_block || error == asio::error::try_again) {
                return;
            }
            REQUIRE_FALSE(error);
            decoder.append(std::span(buffer).first(size));
            while (auto packet = decoder.next()) {
                packets.push_back(std::move(*packet));
            }
        }

        Packet next()
        {
            host.runUntil([this] {
                read();
                return !packets.empty() || disconnected;
            });
            REQUIRE_FALSE(packets.empty());
            auto packet = std::move(packets.front());
            packets.pop_front();
            return packet;
        }

        std::shared_ptr<Session> join(std::uint32_t id)
        {
            send(ClientHello{ProtocolVersion});
            send(ContentHello{ContentId});
            host.runUntil([this] {
                return !host.sessions.empty() && host.sessions.back()->awaitingAdmission();
            });
            const auto session = host.sessions.back();
            session->admit(id, 600);
            CHECK(decodeServerHello(next()).accepted);
            CHECK(decodeWorldJoined(next()).selfId == id);
            return session;
        }

        GameplayTick nextTick()
        {
            GameplayTickDecoder tickDecoder;
            for (std::size_t frame = 0; frame < MaxGameplayTickFrames; ++frame) {
                if (auto tick = tickDecoder.accept(next())) {
                    return std::move(*tick);
                }
            }
            throw std::runtime_error("Expected a complete gameplay tick");
        }
    };

    void collectCommands(Host& host, std::vector<eld::elserver::ReceivedCommand>& commands,
                         std::size_t count)
    {
        host.runUntil([&] {
            auto batch = host.ingress.take();
            commands.insert(commands.end(), std::make_move_iterator(batch.begin()),
                            std::make_move_iterator(batch.end()));
            return commands.size() >= count;
        });
        REQUIRE(commands.size() == count);
    }

    GameplayTick state(std::uint32_t tick, std::uint32_t owner,
                       std::initializer_list<std::uint32_t> roster)
    {
        GameplayTick result;
        result.world.tick = tick;
        result.owner.tick = tick;
        result.owner.playerId = owner;
        result.owner.inventoryRevision = owner;
        result.owner.inventory[0] = ItemStackState{100 + owner, 2};
        result.owner.woodcuttingExperience = owner * 100;
        result.actors.tick = tick;
        for (const auto id : roster) {
            result.world.players.push_back({id, {3232, 3232, 0}, Facing::South});
            result.actors.entries.push_back({id, ActorPoseKind::Idle, {}});
        }
        return result;
    }
}

TEST_CASE("Gameplay admission requires matching protocol and content before a player joins")
{
    Host host;
    Peer legacy(host);
    legacy.send(ClientHello{3});
    CHECK_FALSE(decodeServerHello(legacy.next()).accepted);

    Peer differentContent(host);
    differentContent.send(ClientHello{ProtocolVersion});
    differentContent.send(ContentHello{ContentId + 1});
    CHECK(decodeJoinRefusal(differentContent.next()) == JoinRefusal::IncompatibleContent);

    Peer earlyCommand(host);
    earlyCommand.send(ClientHello{ProtocolVersion});
    earlyCommand.send(ChopRequest{1, {1, 1}});
    host.runUntil([&] {
        earlyCommand.read();
        return earlyCommand.disconnected;
    });
    CHECK_FALSE(host.sessions.back()->playerId());
    CHECK(host.ingress.take().empty());
}

TEST_CASE("Authenticated gameplay ingress keeps receive order across connections")
{
    Host host;
    Peer first(host);
    first.join(10);
    Peer second(host);
    second.join(20);

    // Accept player 10 first, but player 20 reaches the server first.
    second.send(ChopRequest{1, {3, 12}});
    std::vector<eld::elserver::ReceivedCommand> commands;
    collectCommands(host, commands, 1);
    first.send(TakeRequest{1, 44});
    first.send(TakeRequest{1, 44});
    first.send(DropRequest{2, 0, 19, 1});
    first.send(CancelActionRequest{3, 1});
    first.send(WalkRequest{4, {3232, 3232, 0}, {{0, -1}}});
    collectCommands(host, commands, 6);
    CHECK(commands.front().playerId == 20);
    CHECK(std::get<ChopRequest>(std::get<GameplayRequest>(commands.front().value)).target.revision == 12);
    CHECK(commands[1].playerId == 10);
    CHECK(std::get<TakeRequest>(std::get<GameplayRequest>(commands[1].value)).groundItemId == 44);
    CHECK(std::get<eld::elserver::DuplicateCommand>(commands[2].value).sequence == 1);
    CHECK(std::get<DropRequest>(std::get<GameplayRequest>(commands[3].value)).inventoryRevision == 19);
    CHECK(std::get<CancelActionRequest>(std::get<GameplayRequest>(commands[4].value)).actionSequence == 1);
    CHECK(std::get<WalkRequest>(std::get<GameplayRequest>(commands[5].value)).sequence == 4);

    first.send(TakeRequest{6, 44}); // The missing fifth sequence cannot overtake earlier commands.
    host.runUntil([&] {
        first.read();
        return first.disconnected;
    });
    CHECK(host.ingress.take().empty());
}

TEST_CASE("Gameplay command overflow removes only the closed player's pending work")
{
    Host host;
    Peer first(host);
    first.join(1);
    Peer second(host);
    second.join(2);

    second.send(TakeRequest{1, 18});
    for (std::uint32_t sequence = 1; sequence <= GameplayIngress::MaxPendingPerPlayer + 1; ++sequence) {
        first.send(ChopRequest{sequence, {4, 2}});
    }
    host.runUntil([&] {
        first.read();
        return first.disconnected;
    });

    const auto commands = host.ingress.take();
    REQUIRE(commands.size() == 1);
    CHECK(commands[0].playerId == 2);

    Peer rejoined(host);
    rejoined.join(3);
    rejoined.send(TakeRequest{1, 18});
    std::vector<eld::elserver::ReceivedCommand> reconnect;
    collectCommands(host, reconnect, 1);
    CHECK(reconnect[0].playerId == 3);
    CHECK(commandSequence(std::get<GameplayRequest>(reconnect[0].value)) == 1);
}

TEST_CASE("Gameplay snapshots isolate private state and give a late join the current world")
{
    Host host;
    Peer first(host);
    const auto firstSession = first.join(1);
    auto firstView = state(5, 1, {1});
    firstView.objects = {{{9, 3}, 1, "oak-start", {3230, 3230, 0}, 1, 1, ObjectStage::Depleted}};
    firstView.groundItems = {{4, {9, 4}, {3232, 3232, 0}}};
    REQUIRE(firstSession->sendGameplayTick(firstView));
    CHECK(first.nextTick().groundItems.size() == 1);

    Peer second(host);
    const auto secondSession = second.join(2);
    auto secondView = state(6, 2, {1, 2});
    secondView.objects = firstView.objects;
    secondView.actors.entries[0].kind = ActorPoseKind::Chop;
    secondView.actors.entries[0].chop = ChopPose{3, 12, 4};

    CHECK_THROWS(firstSession->sendGameplayTick(secondView));
    REQUIRE(secondSession->sendGameplayTick(secondView));
    const auto joined = second.nextTick();
    CHECK(joined.objects == firstView.objects);
    CHECK(joined.actors.entries[0].chop == secondView.actors.entries[0].chop);
    CHECK(joined.groundItems.empty());
    CHECK(joined.owner.playerId == 2);
    CHECK(joined.owner.inventory != firstView.owner.inventory);
    CHECK(joined.owner.woodcuttingExperience != firstView.owner.woodcuttingExperience);
}

TEST_CASE("Gameplay ClientSession uses one allocator and delivers complete state changes")
{
    Host host;
    eld::client::ClientSession client(ContentId);
    client.connect("127.0.0.1", host.server.port());
    CHECK_FALSE(client.sendGameplay(TakeRequest{0, 7}));
    host.runUntil([&] { return !host.sessions.empty() && host.sessions.back()->awaitingAdmission(); });
    const auto session = host.sessions.back();
    session->admit(1, 600);
    auto first = state(1, 1, {1});
    REQUIRE(session->sendGameplayTick(first));

    std::deque<eld::client::ServerMessage> messages;
    const auto collect = [&] {
        for (auto& message : client.takeMessages()) {
            messages.push_back(std::move(message));
        }
    };
    host.runUntil([&] {
        collect();
        return messages.size() >= 2;
    });
    REQUIRE(std::holds_alternative<GameplayTick>(messages.back()));

    CHECK(client.sendGameplay(ChopRequest{0, {4, 3}}) == 1);
    CHECK(client.sendGameplay(WalkRequest{0, {3232, 3232, 0}, {{1, 0}}}) == 2);
    CHECK(client.sendGameplay(CancelActionRequest{0, 1}) == 3);
    CHECK(client.sendGameplay(EquipRequest{0, 2, 1, 3}) == 4);
    CHECK(client.sendGameplay(AttackNpcRequest{0, {7, 1}}) == 5);
    CHECK(client.sendGameplay(UnequipRequest{0, EquipmentSlot::Weapon, 2, 4}) == 6);
    std::vector<eld::elserver::ReceivedCommand> commands;
    collectCommands(host, commands, 6);
    CHECK(commandSequence(std::get<GameplayRequest>(commands.back().value)) == 6);

    for (std::uint32_t tick = 2; tick < 76; ++tick) {
        first.world.tick = tick;
        first.owner.tick = tick;
        first.actors.tick = tick;
        REQUIRE(session->sendGameplayTick(first));
        host.io.run_for(1ms);
    }
    first.world.tick = first.owner.tick = first.actors.tick = 76;
    first.events.push_back(CommandReceipt{76, 3, OutcomeCode::Accepted});
    first.events.push_back(ActionOutcome{76, 1, OutcomeCode::Cancelled});
    REQUIRE(session->sendGameplayTick(first));

    host.runUntil([&] {
        collect();
        const auto* tick = std::get_if<GameplayTick>(&messages.back());
        return tick && tick->world.tick == 76;
    });
    CHECK(std::get<GameplayTick>(messages.back()).events == first.events);
    CHECK(messages.size() < 76);
}

TEST_CASE("Combat sessions deliver recipient views and accept a new life reference on reconnect")
{
    Host host;
    Peer first(host);
    const auto firstSession = first.join(1);
    Peer second(host);
    const auto secondSession = second.join(2);

    const auto combatState = [](std::uint32_t tick, std::uint32_t owner, std::uint32_t other,
                                NpcRef target) {
        auto result = owner < other ? state(tick, owner, {owner, other}) : state(tick, owner, {other, owner});
        auto& combat = result.combat.emplace();
        combat.owner.playerId = owner;
        combat.owner.equipmentRevision = 0x100000000ULL + owner;
        combat.owner.health = {10, 10};
        combat.owner.attack.experience = owner * 100;
        for (const auto& player : result.world.players) {
            combat.players.push_back({player.playerId, 1, 0, {10, 10}});
        }
        combat.npcs.push_back({target, 1, {3233, 3232, 0}, Facing::West, 1, {5, 5}});
        return result;
    };

    const NpcRef initial{5, 8};
    auto firstView = combatState(10, 1, 2, initial);
    auto secondView = combatState(10, 2, 1, initial);
    firstView.groundItems = {{7, {6, 1}, {3233, 3232, 0}}};
    firstView.combatEvents = secondView.combatEvents = {
        MeleeSwing{10, 1, {CombatActorKind::Npc, 5, 8}, {CombatActorKind::Player, 1, 1}, 0, true, 0, 10}
    };
    REQUIRE(firstSession->sendGameplayTick(firstView));
    REQUIRE(secondSession->sendGameplayTick(secondView));
    const auto firstSnapshot = first.nextTick();
    const auto secondSnapshot = second.nextTick();
    REQUIRE(firstSnapshot.combat);
    REQUIRE(secondSnapshot.combat);
    CHECK(firstSnapshot.combat->owner == firstView.combat->owner);
    CHECK(secondSnapshot.combat->owner == secondView.combat->owner);
    CHECK(firstSnapshot.combat->owner != secondSnapshot.combat->owner);
    CHECK(firstSnapshot.combat->npcs == secondSnapshot.combat->npcs);
    CHECK(firstSnapshot.combatEvents == secondSnapshot.combatEvents);
    CHECK(firstSnapshot.groundItems.size() == 1);
    CHECK(secondSnapshot.groundItems.empty());

    const EquipRequest equip{1, 3, firstSnapshot.owner.inventoryRevision,
        firstSnapshot.combat->owner.equipmentRevision};
    first.send(equip);
    first.send(AttackNpcRequest{2, initial});
    first.send(AttackNpcRequest{2, initial});
    first.send(TakeRequest{3, 7});
    second.send(TakeRequest{1, 7});
    std::vector<eld::elserver::ReceivedCommand> commands;
    collectCommands(host, commands, 5);

    std::vector<eld::elserver::ReceivedCommand> firstCommands;
    for (const auto& command : commands) {
        if (command.playerId == 1) {
            firstCommands.push_back(command);
        } else {
            CHECK(command.playerId == 2);
            CHECK(std::get<TakeRequest>(std::get<GameplayRequest>(command.value)).groundItemId == 7);
        }
    }
    REQUIRE(firstCommands.size() == 4);
    CHECK(std::get<EquipRequest>(std::get<GameplayRequest>(firstCommands[0].value)) == equip);
    CHECK(std::get<AttackNpcRequest>(std::get<GameplayRequest>(firstCommands[1].value)).target == initial);
    CHECK(std::get<eld::elserver::DuplicateCommand>(firstCommands[2].value).sequence == 2);
    CHECK(std::get<TakeRequest>(std::get<GameplayRequest>(firstCommands[3].value)).groundItemId == 7);

    first.socket.close();
    host.runUntil([&] { return firstSession->closed(); });
    eld::client::ClientSession replacement(ContentId);
    replacement.connect("127.0.0.1", host.server.port());
    host.runUntil([&] { return host.sessions.size() == 3 && host.sessions.back()->awaitingAdmission(); });
    const auto replacementSession = host.sessions.back();
    replacementSession->admit(3, 600);
    const NpcRef respawned{5, 9};
    REQUIRE(replacementSession->sendGameplayTick(combatState(11, 3, 2, respawned)));

    std::optional<GameplayTick> rejoined;
    host.runUntil([&] {
        for (auto& message : replacement.takeMessages()) {
            if (auto* tick = std::get_if<GameplayTick>(&message)) {
                rejoined = std::move(*tick);
            }
        }
        return rejoined.has_value();
    });
    REQUIRE(rejoined->combat);
    CHECK(rejoined->owner.playerId == 3);
    CHECK(rejoined->combat->owner.playerId == 3);
    CHECK(rejoined->combat->npcs[0].ref == respawned);
    CHECK(rejoined->combatEvents.empty());
    CHECK(rejoined->groundItems.empty());
    CHECK(replacement.sendGameplay(AttackNpcRequest{0, respawned}) == 1);

    commands.clear();
    collectCommands(host, commands, 1);
    CHECK(commands[0].playerId == 3);
    CHECK(std::get<AttackNpcRequest>(std::get<GameplayRequest>(commands[0].value)) ==
        AttackNpcRequest{1, respawned});
}

TEST_CASE("Ordered Take requests over TCP cannot duplicate a published Bones pile")
{
    namespace game = eld::game;
    using eld::elserver::advanceGameplayTick;
    using eld::elserver::makeGameplayView;
    constexpr auto Bones = game::ItemId{6};
    auto content = game::test::basicContent();
    content.items.push_back({Bones, 1});
    content.startingItems.push_back({Bones, 1});
    content.groundItems.privateTicks = 0;
    auto spatial = game::test::spatialWorld(content);
    game::GameWorld world(std::move(spatial), {{8, 7, 0}, {7, 7, 0}}, 2, std::move(content));

    Host host;
    Peer first(host);
    const auto firstId = world.join().value();
    const auto firstSession = first.join(firstId);
    Peer second(host);
    const auto secondId = world.join().value();
    const auto secondSession = second.join(secondId);

    // Seed the loot handoff through the existing ground store. The production
    // melee simulation supplies the published pile after the defeat.
    const auto revision = world.players().at(firstId).inventory.revision();
    first.send(DropRequest{1, 1, revision, 1});
    std::vector<eld::elserver::ReceivedCommand> commands;
    collectCommands(host, commands, 1);
    auto events = advanceGameplayTick(world, commands);
    REQUIRE(firstSession->sendGameplayTick(makeGameplayView(world, firstId, events)));
    REQUIRE(secondSession->sendGameplayTick(makeGameplayView(world, secondId, events)));
    const auto ground = first.nextTick().groundItems;
    REQUIRE(ground.size() == 1);
    CHECK(second.nextTick().groundItems == ground);

    commands.clear();
    second.send(TakeRequest{1, ground[0].groundItemId});
    collectCommands(host, commands, 1);
    first.send(TakeRequest{2, ground[0].groundItemId});
    collectCommands(host, commands, 2);

    events = advanceGameplayTick(world, commands);
    REQUIRE(firstSession->sendGameplayTick(makeGameplayView(world, firstId, events)));
    REQUIRE(secondSession->sendGameplayTick(makeGameplayView(world, secondId, events)));
    const auto firstView = first.nextTick();
    const auto secondView = second.nextTick();
    CHECK(firstView.groundItems.empty());
    CHECK(secondView.groundItems.empty());
    CHECK(std::ranges::find(firstView.events, GameplayEvent{
        ActionOutcome{2, 2, OutcomeCode::TargetUnavailable}}) != firstView.events.end());
    CHECK(std::ranges::find(secondView.events, GameplayEvent{
        ActionOutcome{2, 1, OutcomeCode::Completed}}) != secondView.events.end());
    CHECK(game::test::quantity(world.players().at(firstId).inventory, Bones) == 0);
    CHECK(game::test::quantity(world.players().at(secondId).inventory, Bones) == 2);
}

TEST_CASE("Two v4 sessions share one Goblin defeat, one Bones award, and a new life on reconnect")
{
    namespace game = eld::game;
    using eld::elserver::advanceGameplayTick;
    using eld::elserver::makeGameplayView;
    auto content = game::test::goblinContent();
    content.npcDefinitions[0].maxHealth = 2;
    content.npcDefinitions[0].loot = game::ItemStack{game::test::Bones, 1};
    content.npcDefinitions[0].retaliationDelayTicks = 20;
    content.npcDefinitions[0].attackRoll = 0;
    content.npcDefinitions[0].maxHit = 0;
    content.npcDefinitions[0].deathTicks = 1;
    content.npcDefinitions[0].respawnTicks = 5;
    content.equipment[0].stabAttack = 200;
    content.groundItems.privateTicks = 2;
    auto spatial = game::test::spatialWorld(content);
    const std::array<std::uint32_t, 6> rolls{1, 0, 1, 1, 0, 1};
    std::size_t nextRoll = 0;
    game::GameWorld world(std::move(spatial), {{9, 10, 0}, {10, 9, 0}, {8, 10, 0}}, 3,
        std::move(content), [&](std::uint32_t) { return rolls.at(nextRoll++); });

    Host host;
    Peer first(host);
    const auto firstId = world.join().value();
    const auto firstSession = first.join(firstId);
    Peer second(host);
    const auto secondId = world.join().value();
    const auto secondSession = second.join(secondId);
    std::vector<eld::elserver::ReceivedCommand> commands;

    const auto publish = [&] {
        const auto events = advanceGameplayTick(world, commands);
        commands.clear();
        REQUIRE(firstSession->sendGameplayTick(makeGameplayView(world, firstId, events)));
        REQUIRE(secondSession->sendGameplayTick(makeGameplayView(world, secondId, events)));
        return std::pair{first.nextTick(), second.nextTick()};
    };
    const auto advance = [&](std::size_t count) {
        if (count != 0) {
            collectCommands(host, commands, count);
        }
        return publish();
    };

    auto [firstView, secondView] = advance(0);
    REQUIRE(firstView.combat);
    REQUIRE(secondView.combat);
    const auto target = firstView.combat->npcs.at(0).ref;
    const auto weapon = static_cast<std::size_t>(EquipmentSlot::Weapon);
    first.send(EquipRequest{1, 0, firstView.owner.inventoryRevision, firstView.combat->owner.equipmentRevision});
    second.send(EquipRequest{1, 0, secondView.owner.inventoryRevision, secondView.combat->owner.equipmentRevision});
    std::tie(firstView, secondView) = advance(2);
    CHECK(firstView.combat->owner.equipment[weapon] == ItemStackState{5, 1});
    CHECK(secondView.combat->owner.equipment[weapon] == ItemStackState{5, 1});

    first.send(UnequipRequest{2, EquipmentSlot::Weapon, firstView.owner.inventoryRevision, 0});
    std::tie(firstView, secondView) = advance(1);
    CHECK(std::ranges::find(firstView.events, GameplayEvent{
        CommandReceipt{world.tick(), 2, OutcomeCode::StaleEquipment}}) != firstView.events.end());
    CHECK(secondView.events.empty());
    CHECK(firstView.combat->owner.equipment[weapon] == ItemStackState{5, 1});

    second.send(AttackNpcRequest{2, target});
    collectCommands(host, commands, 1);
    first.send(AttackNpcRequest{3, target});
    std::tie(firstView, secondView) = advance(2);

    std::size_t defeats = 0;
    const auto tally = [&] {
        CHECK(firstView.combatEvents == secondView.combatEvents);
        for (const auto& event : firstView.combatEvents) {
            if (const auto* life = std::get_if<LifeChanged>(&event);
                life && life->actor.kind == CombatActorKind::Npc && life->phase == LifePhase::Dying) {
                CHECK(life->actor.generation == target.generation);
                ++defeats;
            }
        }
    };
    tally();
    for (int ticks = 0; ticks < 12 && secondView.groundItems.empty(); ++ticks) {
        std::tie(firstView, secondView) = advance(0);
        tally();
    }
    REQUIRE(defeats == 1);
    CHECK(firstView.combat->owner.attack.experience == 40);
    CHECK(secondView.combat->owner.attack.experience == 40);
    REQUIRE(secondView.groundItems.size() == 1);
    CHECK(firstView.groundItems.empty());
    CHECK(secondView.groundItems.front().stack == ItemStackState{6, 1});
    const auto pile = secondView.groundItems.front().groundItemId;

    first.send(TakeRequest{4, pile});
    std::tie(firstView, secondView) = advance(1);
    CHECK(std::ranges::find(firstView.events, GameplayEvent{
        CommandReceipt{world.tick(), 4, OutcomeCode::TargetUnavailable}}) != firstView.events.end());
    std::tie(firstView, secondView) = advance(0);
    REQUIRE(firstView.groundItems.size() == 1);

    first.send(TakeRequest{5, pile});
    collectCommands(host, commands, 1);
    second.send(TakeRequest{3, pile});
    std::tie(firstView, secondView) = advance(2);
    CHECK(firstView.groundItems.empty());
    CHECK(secondView.groundItems.empty());
    const auto firstBones = game::test::quantity(world.players().at(firstId).inventory, game::test::Bones);
    const auto secondBones = game::test::quantity(world.players().at(secondId).inventory, game::test::Bones);
    CHECK(firstBones == 1);
    CHECK(secondBones == 0);

    for (int ticks = 0; ticks < 12; ++ticks) {
        if (!firstView.combat->npcs.empty() && firstView.combat->npcs[0].ref.generation != target.generation) {
            break;
        }
        std::tie(firstView, secondView) = advance(0);
    }
    REQUIRE(firstView.combat->npcs.size() == 1);
    const auto respawned = firstView.combat->npcs[0].ref;
    CHECK(respawned.id == target.id);
    REQUIRE(respawned.generation > target.generation);
    first.send(AttackNpcRequest{6, target});
    std::tie(firstView, secondView) = advance(1);
    CHECK(std::ranges::find(firstView.events, GameplayEvent{
        CommandReceipt{world.tick(), 6, OutcomeCode::StaleTarget}}) != firstView.events.end());

    first.socket.close();
    host.runUntil([&] { return firstSession->closed(); });
    world.leave(firstId);
    Peer returning(host);
    const auto newId = world.join().value();
    CHECK(newId != firstId);
    const auto returningSession = returning.join(newId);
    const auto joinEvents = advanceGameplayTick(world, {});
    REQUIRE(returningSession->sendGameplayTick(makeGameplayView(world, newId, joinEvents)));
    const auto rejoined = returning.nextTick();
    REQUIRE(rejoined.combat);
    CHECK(rejoined.combat->owner.playerId == newId);
    CHECK(rejoined.combat->owner.attack.experience == 0);
    CHECK_FALSE(rejoined.combat->owner.equipment[weapon]);
    CHECK(rejoined.combat->npcs[0].ref == respawned);
    CHECK(rejoined.groundItems.empty());
}
