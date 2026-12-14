#include <array>
#include <chrono>
#include <deque>
#include <iterator>
#include <string>

#include <catch2/catch_test_macros.hpp>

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
    legacy.send(ClientHello{2});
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
    std::vector<eld::elserver::ReceivedCommand> commands;
    collectCommands(host, commands, 3);
    CHECK(commandSequence(std::get<GameplayRequest>(commands.back().value)) == 3);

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
