#include <array>
#include <chrono>
#include <thread>

#include <catch2/catch_test_macros.hpp>

#include "HelloPackets.h"
#include "ProtocolVersion.h"
#include "network/ClientSession.h"

TEST_CASE("Idle snapshots collapse while client startup preserves join and roster changes")
{
    using namespace std::chrono_literals;
    using namespace eld::protocol;
    using asio::ip::tcp;

    asio::io_context io;
    tcp::acceptor listener(io, {asio::ip::address_v4::loopback(), 0});
    eld::client::ClientSession client;
    client.connect("127.0.0.1", listener.local_endpoint().port());
    auto peer = listener.accept();

    std::vector<std::uint8_t> bytes;
    const auto append = [&bytes](const auto& message) {
        const auto frame = encode(message);
        bytes.insert(bytes.end(), frame.begin(), frame.end());
    };

    append(ServerHello{true, ProtocolVersion});
    append(WorldJoined{1, 600});
    GameplayTick snapshot;
    snapshot.world.players.push_back({1, {3232, 3232, 0}, Facing::South});
    snapshot.actors.entries.push_back({1, ActorPoseKind::Idle, {}});
    snapshot.owner.playerId = 1;
    const auto appendTick = [&] (std::uint32_t tick) {
        snapshot.world.tick = snapshot.owner.tick = snapshot.actors.tick = tick;
        const auto frame = encodeGameplayTick(snapshot);
        bytes.insert(bytes.end(), frame.begin(), frame.end());
    };
    for (std::uint32_t tick = 1; tick <= 100; ++tick) {
        appendTick(tick);
    }
    snapshot.world.players.push_back({2, {3231, 3232, 0}, Facing::North});
    snapshot.actors.entries.push_back({2, ActorPoseKind::Idle, {}});
    appendTick(101);

    asio::write(peer, asio::buffer(bytes));
    peer.shutdown(tcp::socket::shutdown_send);

    // Wait for the client to receive EOF and close before draining the mailbox.
    peer.non_blocking(true);
    std::error_code error;
    std::array<std::uint8_t, 16> hello{};
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    do {
        peer.read_some(asio::buffer(hello), error);
        if (error == asio::error::eof) {
            break;
        }
        REQUIRE((!error || error == asio::error::would_block || error == asio::error::try_again));
        std::this_thread::sleep_for(1ms);
    } while (std::chrono::steady_clock::now() < deadline);
    REQUIRE(error == asio::error::eof);
    client.stop();

    const auto messages = client.takeMessages();
    REQUIRE(messages.size() == 4);
    CHECK(std::get<WorldJoined>(messages[0]).selfId == 1);
    CHECK(std::get<GameplayTick>(messages[1]).world.tick == 100);
    CHECK(std::get<GameplayTick>(messages[1]).world.players.size() == 1);
    CHECK(std::get<GameplayTick>(messages[2]).world.players == snapshot.world.players);
    CHECK(std::holds_alternative<eld::client::Disconnected>(messages[3]));
}
