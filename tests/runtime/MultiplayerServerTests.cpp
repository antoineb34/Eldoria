#include <algorithm>
#include <array>
#include <chrono>
#include <deque>
#include <optional>
#include <stdexcept>

#include <catch2/catch_test_macros.hpp>

#include "app/LiveGameplayTiming.h"
#include "app/ServerRunLoop.h"
#include "game/GameWorld.h"
#include "HelloPackets.h"
#include "GameplayTick.h"
#include "Opcodes.h"
#include "PacketDecoder.h"
#include "ProtocolVersion.h"
#include "TcpServer.h"
#include "WalkPackets.h"
#include "WorldPackets.h"

namespace
{
    using namespace std::chrono_literals;
    using asio::ip::tcp;
    using namespace eld::protocol;
    using eld::game::GameWorld;
    using eld::elserver::ServerRunLoop;
    using eld::world::TilePosition;

    eld::world::Region region(int originX)
    {
        const auto id = eld::world::World::regionId({originX / eld::world::World::RegionSize, 0});
        return eld::world::Region(id.value());
    }

    GameWorld testWorld()
    {
        eld::world::World world;
        auto west = region(0);
        auto east = region(64);
        east.collision.blockTile({64, 2, 0});
        east.collision.blockEdge({64, 5, 0}, -1, 0);
        world.insertRegion(std::move(west));
        world.insertRegion(std::move(east));
        return {std::move(world), {{63, 1, 0}, {63, 5, 0}}, 2};
    }

    struct RunningServer
    {
        asio::io_context io;
        GameWorld world = testWorld();
        ServerRunLoop loop;
        eld::network::TcpServer server{io, {asio::ip::address_v4::loopback(), 0},
            [this](auto transport) { loop.addConnection(std::move(transport)); }};

        explicit RunningServer(std::chrono::milliseconds interval = 40ms) : loop(io, world, interval)
        {
            server.start();
            loop.start();
        }
    };

    struct Peer
    {
        RunningServer& server;
        tcp::socket socket{server.io};
        PacketDecoder decoder;
        GameplayTickDecoder tickDecoder;
        std::deque<Packet> packets;
        bool disconnected = false;

        explicit Peer(RunningServer& running) : server(running)
        {
            socket.connect({asio::ip::address_v4::loopback(), server.server.port()});
            socket.non_blocking(true);
        }

        void send(const auto& packet)
        {
            const auto frame = encode(packet);
            asio::write(socket, asio::buffer(frame));
        }

        void collect()
        {
            std::array<std::uint8_t, 4096> bytes{};
            std::error_code error;
            const auto size = socket.read_some(asio::buffer(bytes), error);
            if (error == asio::error::eof || error == asio::error::connection_reset) {
                disconnected = true;
                return;
            }
            if (error == asio::error::would_block || error == asio::error::try_again) {
                return;
            }
            REQUIRE_FALSE(error);
            decoder.append(std::span(bytes).first(size));
            while (auto packet = decoder.next()) {
                packets.push_back(std::move(*packet));
            }
        }

        Packet next()
        {
            const auto limit = std::chrono::steady_clock::now() + 2s;
            while (packets.empty() && !disconnected && std::chrono::steady_clock::now() < limit) {
                server.io.run_for(10ms);
                collect();
            }
            REQUIRE_FALSE(packets.empty());
            auto packet = std::move(packets.front());
            packets.pop_front();
            return packet;
        }

        WorldJoined join()
        {
            send(ClientHello{ProtocolVersion});
            send(ContentHello{MovementDemoCompatibilityId});
            CHECK(decodeServerHello(next()).accepted);
            return decodeWorldJoined(next());
        }

        GameplayTick nextTick()
        {
            for (std::size_t frame = 0; frame < MaxGameplayTickFrames; ++frame) {
                if (auto tick = tickDecoder.accept(next())) {
                    return std::move(*tick);
                }
            }
            throw std::runtime_error("Expected gameplay tick did not arrive");
        }

        WorldSnapshot snapshot(const auto& matches)
        {
            for (int sample = 0; sample < 20; ++sample) {
                auto snapshot = nextTick().world;
                if (matches(snapshot)) {
                    return snapshot;
                }
            }
            throw std::runtime_error("Expected snapshot did not arrive");
        }
    };
}

TEST_CASE("Live running publishes every adjacent step to both peers at the run cadence")
{
    RunningServer server(eld::app::PlayerRunStep);
    Peer mover(server);
    Peer observer(server);
    const auto runner = mover.join();
    const auto spectator = observer.join();
    REQUIRE(runner.tickMilliseconds == 300);
    CHECK(spectator.tickMilliseconds == runner.tickMilliseconds);
    mover.snapshot([](const auto& snapshot) { return snapshot.players.size() == 2; });

    const std::array route{Tile{64, 1, 0}, Tile{65, 1, 0}, Tile{65, 2, 0}, Tile{65, 3, 0}};
    mover.send(WalkRequest{1, {63, 1, 0}, {{1, 0}, {1, 0}, {0, 1}, {0, 1}}});
    auto snapshot = mover.snapshot([](const auto& state) { return state.lastWalkSequence == 1; });
    for (std::size_t step = 0; step < route.size(); ++step) {
        CAPTURE(step);
        CHECK(snapshot.walkOutcome == WalkOutcome::Accepted);
        CHECK(snapshot.stepsTaken == step + 1);
        REQUIRE(snapshot.players.front().playerId == runner.selfId);
        CHECK(snapshot.players.front().tile == route[step]);
        const auto peer = observer.snapshot([&](const auto& state) { return state.tick >= snapshot.tick; });
        CHECK(peer.tick == snapshot.tick);
        CHECK(peer.players == snapshot.players);
        if (step + 1 < route.size()) {
            const auto next = mover.nextTick().world;
            CHECK(next.tick == snapshot.tick + 1);
            snapshot = next;
        }
    }
}

TEST_CASE("Server world validates routes atomically using cross-region collision")
{
    auto world = testWorld();
    const auto id = world.join();
    const auto other = world.join();
    REQUIRE(id);
    REQUIRE(other);
    REQUIRE(id != other);
    CHECK_FALSE(world.join());

    using eld::game::WalkCommand;
    world.advanceTick({
        {*id, WalkCommand{1, {63, 1, 0}, {{64, 1, 0}, {64, 2, 0}}}},
        {*other, WalkCommand{1, {63, 5, 0}, {{64, 5, 0}}}},
    });
    CHECK(world.players().at(*id).position == TilePosition{63, 1, 0});
    CHECK(world.players().at(*id).outcome == eld::game::WalkOutcome::Rejected);
    CHECK(world.players().at(*other).outcome == eld::game::WalkOutcome::Rejected);

    world.advanceTick({{*id, WalkCommand{2, {63, 1, 0}, {{64, 2, 0}}}}});
    CHECK(world.players().at(*id).outcome == eld::game::WalkOutcome::Rejected);
    world.advanceTick({
        {*id, WalkCommand{3, {63, 1, 0}, {{64, 1, 0}, {63, 1, 0}, {62, 1, 0}}}},
        {*other, WalkCommand{2, {63, 5, 0}, {{63, 6, 0}}}},
    });
    CHECK(world.players().at(*id).position == TilePosition{64, 1, 0});
    CHECK(world.players().at(*other).position == TilePosition{63, 6, 0});
    world.advanceTick();
    CHECK(world.players().at(*id).position == TilePosition{63, 1, 0});
    CHECK(world.players().at(*id).stepsTaken == 2);

    world.advanceTick({{*id, WalkCommand{4, {64, 1, 0}, {{65, 1, 0}}}}});
    CHECK(world.players().at(*id).position == TilePosition{63, 1, 0});
    CHECK(world.players().at(*id).stepsTaken == 0);
    CHECK(world.players().at(*id).outcome == eld::game::WalkOutcome::Rejected);

    world.leave(*id);
    world.leave(*id);
    CHECK(world.join() > other);
}

TEST_CASE("Server distributes authoritative joins movement rejection and removal over TCP")
{
    RunningServer server;
    Peer first(server);
    const auto firstId = first.join().selfId;
    const auto alone = first.nextTick().world;
    REQUIRE(alone.players.size() == 1);
    CHECK(alone.players[0].playerId == firstId);

    Peer second(server);
    const auto secondId = second.join().selfId;
    REQUIRE(secondId > firstId);
    const auto secondInitial = second.nextTick().world;
    REQUIRE(secondInitial.players.size() == 2);

    first.send(WalkRequest{1, {63, 1, 0}, {{1, 0}}});
    second.send(WalkRequest{1, {63, 5, 0}, {{0, 1}}});
    const auto moved = first.snapshot([](const auto& snapshot) {
        return snapshot.players.size() == 2 && snapshot.players[0].tile.x == 64 &&
               snapshot.players[1].tile.y == 6;
    });
    CHECK(moved.walkOutcome == WalkOutcome::Accepted);
    CHECK(moved.stepsTaken == 1);

    const auto secondMoved = second.snapshot([&](const auto& snapshot) {
        return snapshot.tick >= moved.tick;
    });
    CHECK(secondMoved.players == moved.players);

    first.send(WalkRequest{2, {64, 1, 0}, {{0, 1}}});
    const auto rejected = first.snapshot([](const auto& snapshot) {
        return snapshot.lastWalkSequence == 2;
    });
    CHECK(rejected.walkOutcome == WalkOutcome::Rejected);
    CHECK(rejected.stepsTaken == 0);
    CHECK(rejected.players == moved.players);

    second.socket.close();
    const auto remaining = first.snapshot([](const auto& snapshot) {
        return snapshot.players.size() == 1;
    });
    CHECK(remaining.players[0].playerId == firstId);

    Peer reconnect(server);
    CHECK(reconnect.join().selfId > secondId);
    CHECK(reconnect.nextTick().world.players.size() == 2);
}

TEST_CASE("Server refuses incompatible and out-of-phase peers without admitting players")
{
    RunningServer server;
    Peer oldClient(server);
    oldClient.send(ClientHello{2});
    const auto refusal = decodeServerHello(oldClient.next());
    CHECK_FALSE(refusal.accepted);
    CHECK(refusal.protocolVersion == ProtocolVersion);

    Peer outOfPhase(server);
    outOfPhase.send(WalkRequest{1, {63, 1, 0}, {{1, 0}}});
    server.io.run_for(100ms);
    outOfPhase.collect();
    CHECK(outOfPhase.disconnected);
    CHECK(server.world.players().empty());
}

TEST_CASE("A paused playtest keeps its client connected and advances no simulation ticks")
{
    RunningServer server;
    Peer peer(server);
    const auto joined = peer.join();
    peer.nextTick();
    server.loop.pause(true);
    const auto pausedAt = server.world.tick();
    server.io.run_for(150ms);
    CHECK(server.world.tick() == pausedAt);
    server.loop.pause(false);
    const auto resumed = peer.snapshot([&](const auto& state) { return state.tick > pausedAt; });
    CHECK(resumed.tick == pausedAt + 1);
    REQUIRE(resumed.players.size() == 1);
    CHECK(resumed.players.front().playerId == joined.selfId);
}
