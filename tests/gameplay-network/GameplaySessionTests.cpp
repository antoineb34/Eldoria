#include <algorithm>
#include <array>
#include <chrono>
#include <deque>
#include <iterator>
#include <string>
#include <tuple>

#include <catch2/catch_test_macros.hpp>

#include "../support/legacy_gameplay/OakwatchWoodcutting.h"
#include "../support/legacy_gameplay/StarterFiremaking.h"
#include "../support/legacy_gameplay/StarterMining.h"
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
        std::uint32_t compatibilityId;
        asio::io_context io;
        GameplayIngress ingress;
        std::vector<std::shared_ptr<Session>> sessions;
        eld::network::TcpServer server{io, {asio::ip::address_v4::loopback(), 0},
            [this](auto transport) {
                sessions.push_back(Session::attach(std::move(transport), ingress, compatibilityId));
            }};

        explicit Host(std::uint32_t profile = ContentId) : compatibilityId(profile)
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
            send(ContentHello{host.compatibilityId});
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
            GameplayTickDecoder tickDecoder(host.compatibilityId == SkillingDraftContentId);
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

TEST_CASE("Skilling draft TCP refuses the opposite Oakwatch content profile before admission",
          "[skilling-transport]")
{
    constexpr auto oakwatch = eld::app::oakwatch::CompatibilityId;
    const std::array profiles{
        std::pair{oakwatch, SkillingDraftContentId},
        std::pair{SkillingDraftContentId, oakwatch}
    };
    for (const auto& [serverProfile, clientProfile] : profiles) {
        CAPTURE(serverProfile, clientProfile);
        Host host(serverProfile);
        Peer mismatched(host);
        auto frames = encode(ClientHello{ProtocolVersion});
        const auto offer = encode(ContentHello{clientProfile});
        const auto replayOffer = encode(ContentHello{serverProfile});
        frames.insert(frames.end(), offer.begin(), offer.end());
        // A second ContentHello with the correct ID cannot repair a refused connection.
        frames.insert(frames.end(), replayOffer.begin(), replayOffer.end());
        asio::write(mismatched.socket, asio::buffer(frames));

        CHECK(decodeJoinRefusal(mismatched.next()) == JoinRefusal::IncompatibleContent);
        host.runUntil([&] {
            mismatched.read();
            return mismatched.disconnected;
        });
        REQUIRE(host.sessions.size() == 1);
        CHECK(host.sessions.front()->closed());
        CHECK_FALSE(host.sessions.front()->playerId());
        CHECK(mismatched.packets.empty());
        CHECK(host.ingress.take().empty());
    }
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

namespace
{
    namespace skillGame = eld::game;
    namespace starter = eld::app::starter;

    struct SkillingPeers
    {
        skillGame::GameWorld& world;
        Host host{SkillingDraftContentId};
        Peer first{host};
        const std::uint32_t firstId = world.join().value();
        const std::shared_ptr<Session> firstSession = first.join(firstId);
        Peer second{host};
        const std::uint32_t secondId = world.join().value();
        const std::shared_ptr<Session> secondSession = second.join(secondId);
        std::vector<eld::elserver::ReceivedCommand> commands;

        explicit SkillingPeers(skillGame::GameWorld& game) : world(game) {}

        std::pair<GameplayTick, GameplayTick> advance()
        {
            const auto events = eld::elserver::advanceGameplayTick(world, commands);
            commands.clear();
            REQUIRE(firstSession->sendGameplayTick(eld::elserver::makeGameplayView(world, firstId, events, SkillingDraftContentId)));
            REQUIRE(secondSession->sendGameplayTick(eld::elserver::makeGameplayView(world, secondId, events, SkillingDraftContentId)));
            return {first.nextTick(), second.nextTick()};
        }

        void collect(std::size_t total)
        {
            collectCommands(host, commands, total);
        }
    };

    void expectPrivateEvent(const GameplayTick& recipient, const GameplayTick& observer,
                            const GameplayEvent& event)
    {
        CHECK(std::ranges::find(recipient.events, event) != recipient.events.end());
        CHECK(observer.events.empty());
    }
}

TEST_CASE("Skilling draft TCP Copper race rejects replay and stale rock identity", "[skilling-transport]")
{
    auto content = skillGame::test::basicContent();
    starter::addMining(content);
    const eld::world::TilePosition rockTile{8, 8, 0};
    // This synthetic world only contains the reference rock.
    content.rockSpawns.resize(1);
    content.rockSpawns.front().anchor = rockTile;
    content.treeSpawns.front().anchor = {12, 12, 0};
    auto spatial = skillGame::test::spatialWorld(content);
    spatial.regionAt(rockTile)->collision.blockTile(rockTile);
    skillGame::GameWorld world(std::move(spatial), {{8, 7, 0}, {7, 8, 0}}, 2,
        std::move(content), [](std::uint32_t) { return 0u; });
    SkillingPeers peers(world);
    const auto rock = world.objects().at(skillGame::WorldObjectId{2}).ref;
    const ObjectRef target{static_cast<std::uint32_t>(rock.id), rock.revision};
    peers.second.send(MineRequest{1, target});
    peers.collect(1);
    peers.first.send(MineRequest{1, target});
    peers.second.send(MineRequest{1, target});
    peers.collect(3);
    auto [first, second] = peers.advance();
    CHECK(first.events == std::vector<GameplayEvent>{CommandReceipt{1, 1, OutcomeCode::Accepted}});
    CHECK(second.events == std::vector<GameplayEvent>{
        CommandReceipt{1, 1, OutcomeCode::Accepted}, CommandReceipt{1, 1, OutcomeCode::Duplicate}});
    REQUIRE(first.skilling);
    REQUIRE(second.skilling);
    REQUIRE(first.skilling->rocks.size() == 1);
    CHECK(first.skilling->rocks == second.skilling->rocks);
    CHECK(first.skilling->rocks.front().ref == target);
    CHECK(first.skilling->rocks.front().stage == ObjectStage::Ready);
    CHECK(first.skilling->poses == std::vector<WorkPose>{
        {peers.firstId, WorkKind::Mine, 1, static_cast<std::uint32_t>(starter::BronzePickaxe), 1},
        {peers.secondId, WorkKind::Mine, 1, static_cast<std::uint32_t>(starter::BronzePickaxe), 1}});
    const auto initialInventory = first.owner.inventory;
    const auto initialRevision = first.owner.inventoryRevision;

    while (world.tick() < 9) {
        std::tie(first, second) = peers.advance();
    }
    CHECK(first.events == std::vector<GameplayEvent>{ActionOutcome{9, 1, OutcomeCode::TargetUnavailable}});
    CHECK(second.events == std::vector<GameplayEvent>{ActionOutcome{9, 1, OutcomeCode::Completed}});
    CHECK(first.owner.inventory == initialInventory);
    CHECK(first.owner.inventoryRevision == initialRevision);
    CHECK(std::ranges::find(second.owner.inventory,
        std::optional{ItemStackState{static_cast<std::uint32_t>(starter::CopperOre), 1}}) !=
        second.owner.inventory.end());
    CHECK(world.players().at(peers.firstId).skills.experience(skillGame::Skill::Mining) == 0);
    CHECK(world.players().at(peers.secondId).skills.experience(skillGame::Skill::Mining) == 175);

    REQUIRE(first.skilling);
    REQUIRE(second.skilling);
    CHECK(first.skilling->ownerId == peers.firstId);
    CHECK(second.skilling->ownerId == peers.secondId);
    CHECK(first.skilling->miningExperience == 0);
    CHECK(second.skilling->miningExperience == 175);
    REQUIRE(first.skilling->rocks.size() == 1);
    CHECK(first.skilling->rocks == second.skilling->rocks);
    CHECK(first.skilling->rocks.front().ref == ObjectRef{target.id, target.revision + 1});
    CHECK(first.skilling->rocks.front().stage == ObjectStage::Depleted);
    CHECK(first.skilling->poses.empty());

    peers.first.send(MineRequest{2, target});
    peers.collect(1);
    std::tie(first, second) = peers.advance();
    expectPrivateEvent(first, second, CommandReceipt{10, 2, OutcomeCode::StaleTarget});

    // Free one slot and admit a different owner while the rock is still depleted.
    peers.first.socket.close();
    peers.host.runUntil([&] { return peers.firstSession->closed(); });
    world.leave(peers.firstId);
    Peer viewer(peers.host);
    const auto viewerId = world.join().value();
    REQUIRE(viewerId != peers.firstId);
    REQUIRE(viewerId != peers.secondId);
    const auto viewerSession = viewer.join(viewerId);
    CHECK(world.tick() == 10);

    const auto advanceWithViewer = [&] {
        const auto events = eld::elserver::advanceGameplayTick(world, peers.commands);
        peers.commands.clear();
        REQUIRE(viewerSession->sendGameplayTick(
            eld::elserver::makeGameplayView(world, viewerId, events, SkillingDraftContentId)));
        REQUIRE(peers.secondSession->sendGameplayTick(
            eld::elserver::makeGameplayView(world, peers.secondId, events, SkillingDraftContentId)));
        return std::pair{viewer.nextTick(), peers.second.nextTick()};
    };

    auto [late, miner] = advanceWithViewer();
    REQUIRE(late.world.tick == 11);
    REQUIRE(late.skilling);
    REQUIRE(miner.skilling);
    CHECK(late.owner.playerId == viewerId);
    CHECK(late.skilling->ownerId == viewerId);
    CHECK(late.owner.inventory == initialInventory);
    CHECK(late.skilling->miningExperience == 0);
    CHECK(late.skilling->firemakingExperience == 0);
    CHECK(miner.skilling->ownerId == peers.secondId);
    CHECK(miner.skilling->miningExperience == 175);
    CHECK(late.events.empty());

    REQUIRE(late.skilling->rocks.size() == 1);
    CHECK(late.skilling->rocks == miner.skilling->rocks);
    const auto depleted = late.skilling->rocks.front();
    CHECK(depleted.ref == ObjectRef{target.id, target.revision + 1});
    CHECK(depleted.placementKey == "varrock-southeast-copper");
    CHECK(depleted.stage == ObjectStage::Depleted);
    const MineRequest captured{1, depleted.ref};

    std::tie(late, miner) = advanceWithViewer();
    REQUIRE(late.world.tick == 12);
    REQUIRE(late.skilling);
    CHECK(late.skilling->rocks == std::vector<RockState>{depleted});

    std::tie(late, miner) = advanceWithViewer();
    REQUIRE(late.world.tick == 13);
    REQUIRE(late.skilling);
    REQUIRE(miner.skilling);
    auto restored = depleted;
    ++restored.ref.revision;
    restored.stage = ObjectStage::Ready;
    CHECK(late.skilling->rocks == std::vector<RockState>{restored});
    CHECK(miner.skilling->rocks == late.skilling->rocks);

    viewer.send(captured);
    peers.collect(1);
    std::tie(late, miner) = advanceWithViewer();
    expectPrivateEvent(late, miner, CommandReceipt{14, 1, OutcomeCode::StaleTarget});
    REQUIRE(late.skilling);
    REQUIRE(miner.skilling);
    CHECK(late.skilling->rocks == std::vector<RockState>{restored});
    CHECK(late.skilling->poses.empty());
    CHECK(late.owner.inventory == initialInventory);
    CHECK(late.skilling->miningExperience == 0);
    CHECK(miner.skilling->miningExperience == 175);
}

TEST_CASE("Skilling draft TCP ignition rejects stale bags and replay and publishes public Ashes",
          "[skilling-transport]")
{
    const eld::world::TilePosition site{9, 10, 0};
    skillGame::GameplayContent content;
    starter::addFiremaking(content, {site});
    content.startingItems.push_back({starter::OrdinaryLogs, 1});
    auto spatial = skillGame::test::spatialWorld(content);
    skillGame::GameWorld world(std::move(spatial), {site, {8, 10, 0}}, 2, std::move(content));
    SkillingPeers peers(world);
    auto [first, second] = peers.advance();
    const auto revision = first.owner.inventoryRevision;
    REQUIRE(revision > 0);
    const auto observerInventory = second.owner.inventory;
    REQUIRE(first.skilling);
    REQUIRE(second.skilling);
    CHECK(first.skilling->fires.empty());

    peers.first.send(LightLogRequest{1, 0, 1, revision - 1});
    peers.collect(1);
    std::tie(first, second) = peers.advance();
    expectPrivateEvent(first, second, CommandReceipt{2, 1, OutcomeCode::StaleInventory});
    CHECK(first.owner.inventoryRevision == revision);

    peers.first.send(LightLogRequest{2, 0, 1, revision});
    peers.first.send(LightLogRequest{2, 0, 1, revision});
    peers.collect(2);
    std::tie(first, second) = peers.advance();
    CHECK(first.events == std::vector<GameplayEvent>{
        CommandReceipt{3, 2, OutcomeCode::Accepted}, CommandReceipt{3, 2, OutcomeCode::Duplicate}});
    CHECK(second.events.empty());
    REQUIRE(first.skilling);
    REQUIRE(second.skilling);
    const WorkPose lighting{peers.firstId, WorkKind::LightLog, 2,
        static_cast<std::uint32_t>(starter::Tinderbox), 3};
    CHECK(first.skilling->poses == std::vector<WorkPose>{lighting});
    CHECK(second.skilling->poses == first.skilling->poses);
    peers.first.send(LightLogRequest{3, 0, 1, revision});
    peers.collect(1);
    std::tie(first, second) = peers.advance();
    expectPrivateEvent(first, second, CommandReceipt{4, 3, OutcomeCode::AlreadyActive, 2});
    while (world.tick() < 7) {
        std::tie(first, second) = peers.advance();
    }
    expectPrivateEvent(first, second, ActionOutcome{7, 2, OutcomeCode::Completed});
    CHECK_FALSE(first.owner.inventory[1]);
    CHECK(first.owner.inventoryRevision == revision + 1);
    CHECK(second.owner.inventory == observerInventory);
    CHECK(world.players().at(peers.firstId).skills.experience(skillGame::Skill::Firemaking) == 400);
    CHECK(world.players().at(peers.secondId).skills.experience(skillGame::Skill::Firemaking) == 0);
    REQUIRE(world.activeFires().size() == 1);
    CHECK(world.activeFires().begin()->second.startTick == 7);
    REQUIRE(first.skilling);
    REQUIRE(second.skilling);
    CHECK(first.skilling->ownerId == peers.firstId);
    CHECK(second.skilling->ownerId == peers.secondId);
    CHECK(first.skilling->firemakingExperience == 400);
    CHECK(second.skilling->firemakingExperience == 0);
    CHECK(first.skilling->poses.empty());
    REQUIRE(first.skilling->fires.size() == 1);
    CHECK(first.skilling->fires == second.skilling->fires);
    CHECK(first.skilling->fires.front().startTick == 7);
    CHECK(first.skilling->fires.front().expiryTick == 107);

    while (world.tick() < 107) {
        std::tie(first, second) = peers.advance();
    }
    REQUIRE(first.groundItems.size() == 1);
    CHECK(second.groundItems == first.groundItems);
    CHECK(first.groundItems.front().stack ==
        ItemStackState{static_cast<std::uint32_t>(starter::Ashes), 1});
    CHECK(world.activeFires().empty());

    peers.first.socket.close();
    peers.host.runUntil([&] { return peers.firstSession->closed(); });
    world.leave(peers.firstId);
    Peer returning(peers.host);
    const auto newId = world.join().value();
    REQUIRE(newId != peers.firstId);
    const auto session = returning.join(newId);
    const auto initial = eld::elserver::advanceGameplayTick(world, {});
    REQUIRE(session->sendGameplayTick(eld::elserver::makeGameplayView(world, newId, initial, SkillingDraftContentId)));
    const auto rejoined = returning.nextTick();
    REQUIRE(rejoined.skilling);
    CHECK(rejoined.skilling->ownerId == newId);
    CHECK(rejoined.skilling->firemakingExperience == 0);
    CHECK(rejoined.skilling->miningExperience == 0);
    CHECK(rejoined.skilling->fires.empty());
    CHECK(rejoined.skilling->poses.empty());
    CHECK(rejoined.owner.playerId == newId);
    CHECK(rejoined.owner.inventory[1] == ItemStackState{static_cast<std::uint32_t>(starter::OrdinaryLogs), 1});
    returning.send(LightLogRequest{1, 0, 1, rejoined.owner.inventoryRevision});
    peers.collect(1);
    const auto events = eld::elserver::advanceGameplayTick(world, peers.commands);
    REQUIRE(session->sendGameplayTick(eld::elserver::makeGameplayView(world, newId, events, SkillingDraftContentId)));
    CHECK(returning.nextTick().events == std::vector<GameplayEvent>{
        CommandReceipt{world.tick(), 1, OutcomeCode::Accepted}});
}

TEST_CASE("Skilling draft TCP fire and Ashes are isolated by effective plane", "[skilling-transport]")
{
    const eld::world::TilePosition down{9, 10, 0};
    const eld::world::TilePosition up{9, 10, 1};
    skillGame::GameplayContent content;
    starter::addFiremaking(content, {down, up});
    content.startingItems.push_back({starter::OrdinaryLogs, 1});
    auto spatial = skillGame::test::spatialWorld(content);
    skillGame::GameWorld world(std::move(spatial), {down, up}, 2, std::move(content));
    SkillingPeers peers(world);
    auto [first, second] = peers.advance();
    peers.first.send(LightLogRequest{1, 0, 1, first.owner.inventoryRevision});
    peers.collect(1);
    peers.second.send(LightLogRequest{1, 0, 1, second.owner.inventoryRevision});
    peers.collect(2);
    std::tie(first, second) = peers.advance();
    REQUIRE(first.skilling);
    REQUIRE(second.skilling);
    REQUIRE(first.skilling->poses.size() == 1);
    REQUIRE(second.skilling->poses.size() == 1);
    CHECK(first.skilling->poses.front().playerId == peers.firstId);
    CHECK(second.skilling->poses.front().playerId == peers.secondId);
    while (world.tick() < 105) {
        std::tie(first, second) = peers.advance();
    }
    REQUIRE(first.skilling);
    REQUIRE(second.skilling);
    REQUIRE(first.skilling->fires.size() == 1);
    REQUIRE(second.skilling->fires.size() == 1);
    CHECK(first.skilling->fires.front().id != second.skilling->fires.front().id);
    CHECK(first.skilling->fires.front().tile == Tile{9, 10, 0});
    CHECK(second.skilling->fires.front().tile == Tile{9, 10, 1});
    CHECK(first.skilling->fires.front().startTick == 6);
    CHECK(first.skilling->fires.front().expiryTick == 106);
    CHECK(first.groundItems.empty());
    CHECK(second.groundItems.empty());

    std::tie(first, second) = peers.advance();
    REQUIRE(first.skilling);
    REQUIRE(second.skilling);
    CHECK(first.skilling->fires.empty());
    CHECK(second.skilling->fires.empty());
    REQUIRE(first.groundItems.size() == 1);
    REQUIRE(second.groundItems.size() == 1);
    CHECK(first.groundItems.front().tile == Tile{9, 10, 0});
    CHECK(second.groundItems.front().tile == Tile{9, 10, 1});
    CHECK(first.groundItems.front().stack ==
        ItemStackState{static_cast<std::uint32_t>(starter::Ashes), 1});
    CHECK(second.groundItems.front().stack == first.groundItems.front().stack);
}

TEST_CASE("Skilling draft TCP same-tile ignition and delayed Ashes award once", "[skilling-transport]")
{
    const eld::world::TilePosition site{9, 10, 0};
    const Tile siteTile{9, 10, 0};
    skillGame::GameplayContent content;
    starter::addFiremaking(content, {site});
    content.startingItems.push_back({starter::OrdinaryLogs, 1});
    content.groundItems.maxPiles = 1;
    content.groundItems.lifetimeTicks = 3;
    content.groundItems.privateTicks = 0;
    auto spatial = skillGame::test::spatialWorld(content);
    skillGame::GameWorld world(std::move(spatial), {{8, 10, 0}, site}, 2, std::move(content));
    SkillingPeers peers(world);
    auto [first, second] = peers.advance();

    peers.first.send(WalkRequest{1, {8, 10, 0}, {{1, 0}}});
    peers.collect(1);
    std::tie(first, second) = peers.advance();
    const auto walker = std::ranges::find(first.world.players, peers.firstId, &PlayerState::playerId);
    REQUIRE(walker != first.world.players.end());
    REQUIRE(walker->tile == siteTile);
    const auto firstBeforeIgnition = first.owner;
    const auto secondBeforeIgnition = second.owner;

    // B enters the authoritative queue first. Neither request advances the tick.
    peers.second.send(LightLogRequest{1, 0, 1, second.owner.inventoryRevision});
    peers.collect(1);
    peers.first.send(LightLogRequest{2, 0, 1, first.owner.inventoryRevision});
    peers.collect(2);
    std::tie(first, second) = peers.advance();
    const auto accepted = world.tick();
    CHECK(first.events == std::vector<GameplayEvent>{CommandReceipt{accepted, 2, OutcomeCode::Accepted}});
    CHECK(second.events == std::vector<GameplayEvent>{CommandReceipt{accepted, 1, OutcomeCode::Accepted}});
    REQUIRE(first.skilling);
    REQUIRE(second.skilling);
    CHECK(first.skilling->poses == second.skilling->poses);
    REQUIRE(first.skilling->poses.size() == 2);
    for (const auto& pose : first.skilling->poses) {
        CHECK(pose.kind == WorkKind::LightLog);
        CHECK(pose.poseStartTick == accepted);
    }
    CHECK(first.skilling->fires.empty());
    CHECK(second.skilling->fires.empty());
    while (world.tick() < accepted + 4) {
        std::tie(first, second) = peers.advance();
    }
    const auto ignited = world.tick();
    CHECK(first.events == std::vector<GameplayEvent>{
        ActionOutcome{ignited, 2, OutcomeCode::TargetUnavailable}});
    CHECK(second.events == std::vector<GameplayEvent>{ActionOutcome{ignited, 1, OutcomeCode::Completed}});
    CHECK(first.owner.inventory == firstBeforeIgnition.inventory);
    CHECK(first.owner.inventoryRevision == firstBeforeIgnition.inventoryRevision);
    auto expectedIgnitionBag = secondBeforeIgnition.inventory;
    expectedIgnitionBag[1].reset();
    CHECK(second.owner.inventory == expectedIgnitionBag);
    CHECK(second.owner.inventoryRevision == secondBeforeIgnition.inventoryRevision + 1);
    REQUIRE(first.skilling);
    REQUIRE(second.skilling);
    CHECK(first.skilling->ownerId == peers.firstId);
    CHECK(second.skilling->ownerId == peers.secondId);
    CHECK(first.skilling->firemakingExperience == 0);
    CHECK(second.skilling->firemakingExperience == 400);
    CHECK(first.skilling->poses.empty());
    CHECK(second.skilling->poses.empty());
    REQUIRE(first.skilling->fires.size() == 1);
    CHECK(first.skilling->fires == second.skilling->fires);
    const auto fire = first.skilling->fires.front();
    CHECK(fire.tile == siteTile);
    CHECK(fire.startTick == ignited);
    REQUIRE(fire.expiryTick == ignited + 100);

    peers.first.send(LightLogRequest{3, 0, 1, first.owner.inventoryRevision});
    peers.collect(1);
    std::tie(first, second) = peers.advance();
    expectPrivateEvent(first, second, CommandReceipt{world.tick(), 3, OutcomeCode::TargetUnavailable});
    CHECK(first.owner.inventory == firstBeforeIgnition.inventory);
    CHECK(first.owner.inventoryRevision == firstBeforeIgnition.inventoryRevision);

    while (world.tick() + 2 < fire.expiryTick) {
        std::tie(first, second) = peers.advance();
    }
    // Occupy the only ground slot with a public Tinderbox through the burnout tick.
    peers.second.send(DropRequest{2, 0, second.owner.inventoryRevision, 1});
    peers.collect(1);
    std::tie(first, second) = peers.advance();
    const auto dropped = world.tick();
    expectPrivateEvent(second, first, CommandReceipt{dropped, 2, OutcomeCode::Completed});
    REQUIRE(first.groundItems.size() == 1);
    CHECK(first.groundItems == second.groundItems);
    const auto blocker = first.groundItems.front();
    CHECK(blocker.tile == Tile{8, 10, 0});
    CHECK(blocker.stack == ItemStackState{static_cast<std::uint32_t>(starter::Tinderbox), 1});

    while (world.tick() < dropped + 3) {
        std::tie(first, second) = peers.advance();
        REQUIRE(first.skilling);
        REQUIRE(second.skilling);
        CHECK(first.skilling->fires.empty());
        CHECK(second.skilling->fires.empty());
        if (world.tick() < dropped + 3) {
            CHECK(first.groundItems == std::vector<GroundItemState>{blocker});
            CHECK(second.groundItems == first.groundItems);
        }
    }
    REQUIRE(first.groundItems.size() == 1);
    CHECK(first.groundItems == second.groundItems);
    const auto ash = first.groundItems.front();
    REQUIRE(ash.groundItemId != blocker.groundItemId);
    CHECK(ash.tile == siteTile);
    CHECK(ash.stack == ItemStackState{static_cast<std::uint32_t>(starter::Ashes), 1});

    peers.first.send(TakeRequest{4, blocker.groundItemId});
    peers.collect(1);
    std::tie(first, second) = peers.advance();
    expectPrivateEvent(first, second, CommandReceipt{world.tick(), 4, OutcomeCode::TargetUnavailable});
    CHECK(first.groundItems == std::vector<GroundItemState>{ash});
    CHECK(second.groundItems == first.groundItems);
    const auto firstBeforeTake = first.owner;
    const auto secondBeforeTake = second.owner;

    // Reverse the winner for the Take race. Both peers use the same published pile ID.
    peers.first.send(TakeRequest{5, ash.groundItemId});
    peers.collect(1);
    peers.second.send(TakeRequest{3, ash.groundItemId});
    peers.collect(2);
    std::tie(first, second) = peers.advance();
    const auto taken = world.tick();
    CHECK(first.events == std::vector<GameplayEvent>{
        CommandReceipt{taken, 5, OutcomeCode::Accepted}, ActionOutcome{taken, 5, OutcomeCode::Completed}});
    CHECK(second.events == std::vector<GameplayEvent>{
        CommandReceipt{taken, 3, OutcomeCode::Accepted}, ActionOutcome{taken, 3, OutcomeCode::TargetUnavailable}});
    CHECK(first.groundItems.empty());
    CHECK(second.groundItems.empty());
    auto expectedTakeBag = firstBeforeTake.inventory;
    REQUIRE_FALSE(expectedTakeBag[2]);
    expectedTakeBag[2] = ash.stack;
    CHECK(first.owner.inventory == expectedTakeBag);
    CHECK(first.owner.inventoryRevision == firstBeforeTake.inventoryRevision + 1);
    CHECK(second.owner.inventory == secondBeforeTake.inventory);
    CHECK(second.owner.inventoryRevision == secondBeforeTake.inventoryRevision);
    REQUIRE(first.skilling);
    REQUIRE(second.skilling);
    CHECK(first.skilling->firemakingExperience == 0);
    CHECK(second.skilling->firemakingExperience == 400);

    peers.second.send(TakeRequest{4, ash.groundItemId});
    peers.collect(1);
    std::tie(first, second) = peers.advance();
    expectPrivateEvent(second, first, CommandReceipt{world.tick(), 4, OutcomeCode::TargetUnavailable});
    CHECK(second.owner.inventory == secondBeforeTake.inventory);
    CHECK(second.owner.inventoryRevision == secondBeforeTake.inventoryRevision);
    CHECK(first.owner.inventory == expectedTakeBag);
    CHECK(first.groundItems.empty());
    CHECK(second.groundItems.empty());
}
