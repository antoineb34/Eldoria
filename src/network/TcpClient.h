#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#include "TcpSession.h"

namespace eld::network
{
    // One connection per instance. Configure and stop on the owning thread.
    class TcpClient
    {
    public:
        TcpClient() = default;
        ~TcpClient();

        TcpClient(const TcpClient&) = delete;
        TcpClient& operator=(const TcpClient&) = delete;

        void setPacketHandler(TcpSession::PacketHandler handler);
        void setCloseHandler(TcpSession::CloseHandler handler);
        void connect(const std::string& host, std::uint16_t port);
        bool send(std::vector<std::uint8_t> frame);
        bool connected() const noexcept;
        void stop();

    private:
        asio::io_context io_;
        std::shared_ptr<TcpSession> session_;
        std::thread worker_;
        TcpSession::PacketHandler packetHandler_;
        TcpSession::CloseHandler closeHandler_;
        std::atomic_bool connected_ = false;
        std::atomic_size_t postedBytes_ = 0;
    };
}
