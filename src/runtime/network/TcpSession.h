#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <asio.hpp>

#include "PacketDecoder.h"

namespace eld::network
{
    // Call all methods on the socket's executor, or before the executor starts.
    class TcpSession : public std::enable_shared_from_this<TcpSession>
    {
    public:
        using PacketHandler = std::function<void(const eld::protocol::Packet&)>;
        using CloseHandler = std::function<void(const std::string&)>;

        static constexpr std::size_t MaxQueuedBytes = 16 * 1024;

        explicit TcpSession(asio::ip::tcp::socket socket);

        void setPacketHandler(PacketHandler handler);
        void setCloseHandler(CloseHandler handler);
        void start();
        bool send(std::vector<std::uint8_t> frame);
        void close(std::string reason);
        void closeAfterWrites(std::string reason);

    private:
        void read();
        void writeNext();
        void updateReadDeadline(bool completedFrame);

        asio::ip::tcp::socket socket_;
        asio::steady_timer readDeadline_;
        asio::steady_timer writeDeadline_;
        std::array<std::uint8_t, 4096> readBuffer_{};
        std::deque<std::vector<std::uint8_t>> writeQueue_;
        std::size_t queuedBytes_ = 0;
        eld::protocol::PacketDecoder decoder_;
        PacketHandler packetHandler_;
        CloseHandler closeHandler_;
        std::optional<std::string> closeAfterWritesReason_;
        bool readDeadlineArmed_ = false;
        bool closed_ = false;
    };
}
