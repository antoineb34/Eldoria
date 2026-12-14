#include <array>
#include <chrono>
#include <memory>

#include <catch2/catch_test_macros.hpp>

#include "HelloPackets.h"
#include "TcpSession.h"

namespace
{
    using namespace std::chrono_literals;
    using asio::ip::tcp;

    struct Connection
    {
        asio::io_context io;
        tcp::acceptor listener{io, {asio::ip::address_v4::loopback(), 0}};
        tcp::socket peer{io};
        std::shared_ptr<eld::network::TcpSession> session;

        Connection()
        {
            peer.connect(listener.local_endpoint());
            session = std::make_shared<eld::network::TcpSession>(listener.accept());
        }
    };
}

TEST_CASE("Transport flushes a refusal and reports one close")
{
    Connection connection;
    int closes = 0;
    int received = 0;
    connection.session->setCloseHandler([&](const std::string&) { ++closes; });
    connection.session->setPacketHandler([&](const eld::protocol::Packet&) {
        ++received;
        REQUIRE(connection.session->send(eld::protocol::encode(eld::protocol::ServerHello{false, 2})));
        connection.session->closeAfterWrites("incompatible");
    });

    connection.session->start();
    const auto hello = eld::protocol::encode(eld::protocol::ClientHello{1});
    asio::write(connection.peer, asio::buffer(hello));
    asio::write(connection.peer, asio::buffer(hello));
    connection.io.run_for(1s);

    CHECK(closes == 1);
    CHECK(received == 1);
    connection.session->close("already closed");
    CHECK(closes == 1);

    std::array<std::uint8_t, 6> bytes{};
    REQUIRE(connection.peer.available() == bytes.size());
    asio::read(connection.peer, asio::buffer(bytes));
    eld::protocol::PacketDecoder decoder;
    decoder.append(bytes);
    const auto packet = decoder.next();
    REQUIRE(packet);
    CHECK_FALSE(eld::protocol::decodeServerHello(*packet).accepted);
}

TEST_CASE("EOF midway through a frame publishes a terminal reason once")
{
    Connection connection;
    std::string reason;
    int closes = 0;
    connection.session->setCloseHandler([&](const std::string& message) {
        ++closes;
        reason = message;
    });
    connection.session->start();

    const auto hello = eld::protocol::encode(eld::protocol::ClientHello{2});
    asio::write(connection.peer, asio::buffer(hello.data(), 4));
    connection.peer.shutdown(tcp::socket::shutdown_send);
    connection.io.run_for(1s);

    CHECK(closes == 1);
    CHECK(reason == "read ended with an incomplete frame");
}

TEST_CASE("Transport closes bounded write queues without invalidating an active write")
{
    Connection connection;
    int closes = 0;
    connection.session->setCloseHandler([&](const std::string&) { ++closes; });
    REQUIRE(connection.session->send(std::vector<std::uint8_t>(4096, 3)));
    CHECK_FALSE(connection.session->send(
        std::vector<std::uint8_t>(eld::network::TcpSession::MaxQueuedBytes, 3)));
    connection.io.run_for(1s);
    CHECK(closes == 1);
    CHECK_FALSE(connection.session->send({0, 0, 0}));
}
